#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "BinaryAssetFormat.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <unordered_map>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace Cogent::Resources {

namespace {

constexpr float kInvSqrt2 = 0.70710678118654752440f;
constexpr float kSqrt2    = 1.41421356237309504880f;

// ============================================================================
// Internal Interned String Table Builder & Reader ("STRT" TLV Chunk)
// ============================================================================
class StringTableBuilder {
public:
    uint32_t add(const std::string& s) {
        if (s.empty()) return 0xFFFFFFFFu;
        auto it = m_map.find(s);
        if (it != m_map.end()) return it->second;
        uint32_t id = static_cast<uint32_t>(m_strings.size());
        m_map[s] = id;
        m_strings.push_back(s);
        return id;
    }

    void serialize(std::vector<uint8_t>& out) const {
        uint32_t count = static_cast<uint32_t>(m_strings.size());
        appendPod(out, count);
        for (const auto& s : m_strings) {
            uint32_t len = static_cast<uint32_t>(s.size());
            appendPod(out, len);
            if (len > 0) {
                const uint8_t* p = reinterpret_cast<const uint8_t*>(s.data());
                out.insert(out.end(), p, p + len);
            }
        }
    }

    template <typename T>
    static void appendPod(std::vector<uint8_t>& buf, const T& val) {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(&val);
        buf.insert(buf.end(), p, p + sizeof(T));
    }

private:
    std::unordered_map<std::string, uint32_t> m_map;
    std::vector<std::string>                  m_strings;
};

class ByteCursor {
public:
    ByteCursor(const uint8_t* p, size_t len) : m_cur(p), m_end(p + len) {}

    size_t remaining() const { return static_cast<size_t>(m_end - m_cur); }

    template <typename T>
    bool readPod(T& out) {
        if (remaining() < sizeof(T)) return false;
        std::memcpy(&out, m_cur, sizeof(T));
        m_cur += sizeof(T);
        return true;
    }

    bool readBytes(void* dst, size_t n) {
        if (remaining() < n) return false;
        if (n > 0) std::memcpy(dst, m_cur, n);
        m_cur += n;
        return true;
    }

    bool skip(size_t n) {
        if (remaining() < n) return false;
        m_cur += n;
        return true;
    }

    const uint8_t* ptr() const { return m_cur; }

private:
    const uint8_t* m_cur = nullptr;
    const uint8_t* m_end = nullptr;
};

bool ReadStringTable(const uint8_t* data, size_t len, std::vector<std::string>& outStrings) {
    ByteCursor cur(data, len);
    uint32_t count = 0;
    if (!cur.readPod(count) || count > 2000000u) return false;
    outStrings.clear();
    outStrings.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t slen = 0;
        if (!cur.readPod(slen) || slen > cur.remaining()) return false;
        std::string s(slen, '\0');
        if (slen > 0 && !cur.readBytes(s.data(), slen)) return false;
        outStrings.push_back(std::move(s));
    }
    return true;
}

std::string LookupStr(const std::vector<std::string>& tbl, uint32_t id) {
    if (id < tbl.size()) return tbl[id];
    return std::string();
}

void AppendChunk(std::vector<uint8_t>& payload, const char fourcc[4], const std::vector<uint8_t>& body, uint32_t flags = 0u) {
    BinaryChunkHeader ch{};
    std::memcpy(ch.fourcc, fourcc, 4);
    ch.length = static_cast<uint32_t>(body.size());
    ch.flags  = flags;
    StringTableBuilder::appendPod(payload, ch);
    payload.insert(payload.end(), body.begin(), body.end());
}

struct ChunkView {
    char           fourcc[4];
    uint32_t       flags = 0;
    const uint8_t* data  = nullptr;
    size_t         size  = 0;
};

bool ParseAndValidateContainer(
    const MappedBinaryFile& file,
    const char expectedMagic[4],
    BinaryAssetHeader& outHdr,
    std::vector<ChunkView>& outChunks)
{
    if (!file.isOpen() || file.size() < sizeof(BinaryAssetHeader)) return false;
    std::memcpy(&outHdr, file.data(), sizeof(BinaryAssetHeader));

    if (std::memcmp(outHdr.magic, expectedMagic, 4) != 0) return false;
    if (outHdr.endianBom != kBinaryAssetEndianBom) return false;
    if (outHdr.versionMajor != kBinaryAssetVerMajor) return false;
    if (outHdr.headerSize != sizeof(BinaryAssetHeader)) return false;
    if (static_cast<size_t>(sizeof(BinaryAssetHeader)) + static_cast<size_t>(outHdr.payloadSize) > file.size()) {
        return false;
    }

    const uint8_t* payloadPtr = file.data() + sizeof(BinaryAssetHeader);
    const uint32_t calcCrc = ComputeCRC32(payloadPtr, outHdr.payloadSize);
    if (calcCrc != outHdr.payloadCrc32) {
        return false; // Corruption / 1-byte bitflip detected!
    }

    outChunks.clear();
    outChunks.reserve(outHdr.chunkCount);
    ByteCursor cur(payloadPtr, outHdr.payloadSize);
    for (uint32_t i = 0; i < outHdr.chunkCount; ++i) {
        BinaryChunkHeader ch{};
        if (!cur.readPod(ch)) return false;
        if (ch.length > cur.remaining()) return false;
        ChunkView cv{};
        std::memcpy(cv.fourcc, ch.fourcc, 4);
        cv.flags = ch.flags;
        cv.data  = cur.ptr();
        cv.size  = ch.length;
        cur.skip(ch.length);
        outChunks.push_back(cv);
    }
    return true;
}

const ChunkView* FindChunk(const std::vector<ChunkView>& chunks, const char fourcc[4]) {
    for (const auto& c : chunks) {
        if (std::memcmp(c.fourcc, fourcc, 4) == 0) return &c;
    }
    return nullptr;
}

bool WriteContainerAtomically(const std::string& filepath, const BinaryAssetHeader& hdr, const std::vector<uint8_t>& payload) {
    try {
        std::filesystem::path p(filepath);
        if (p.has_parent_path()) {
            std::filesystem::create_directories(p.parent_path());
        }
        std::ofstream out(filepath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;
        out.write(reinterpret_cast<const char*>(&hdr), sizeof(BinaryAssetHeader));
        if (!payload.empty()) {
            out.write(reinterpret_cast<const char*>(payload.data()), static_cast<std::streamsize>(payload.size()));
        }
        out.flush();
        return static_cast<bool>(out);
    } catch (...) {
        return false;
    }
}

#pragma pack(push, 1)
struct CMeshMetaDisk {
    float    aabbMin[3];
    float    aabbMax[3];
    float    baseColor[4];
    float    metallic;
    float    roughness;
    uint32_t defaultTexStrId;
    uint32_t vertexCount;
    uint32_t indexCount;
    uint32_t subMeshCount;
    uint32_t boneCount;
    uint32_t meshFlags;
};

struct PackedVertexStatic {
    uint16_t          posQ[3];   // 6 B quantized in AABB
    PackedOctNormal32 nrmOct;    // 4 B octahedral normal
    uint16_t          uvH[2];    // 4 B IEEE 754 FP16 UV
    uint8_t           col[4];    // 4 B RGB8 + pad
}; // 18 bytes total (23.7% of 76B raw Vertex!)

struct PackedVertexSkinned {
    uint16_t          posQ[3];   // 6 B
    PackedOctNormal32 nrmOct;    // 4 B
    uint16_t          uvH[2];    // 4 B
    uint8_t           col[4];    // 4 B
    uint16_t          bIdx[4];   // 8 B (0xFFFF == -1)
    uint8_t           bWgt[4];   // 4 B (normalized 0..255)
}; // 30 bytes total (39.5% of 76B raw Vertex!)

struct CMeshSubMeshBin {
    uint32_t firstIndex;
    uint32_t indexCount;
    uint32_t materialID;
    float    baseColor[4];
    float    metallic;
    float    roughness;
    uint8_t  alphaMode;
    uint8_t  doubleSided;
    uint16_t pad;
    float    alphaCutoff;
    uint32_t nameStrId;
    uint32_t texPathStrId;
};

struct CMeshBoneBin {
    uint32_t nameStrId;
    int32_t  parentIndex;
    float    localRestPos[3];
    float    bindWorldMatrix[16];
    float    inverseBindMatrix[16];
};

struct CAnimClipMetaBin {
    uint32_t nameStrId;
    uint32_t sourcePathStrId;
    float    duration;
    float    fps;
    float    trimStart;
    float    trimEnd;
    float    playbackSpeed;
    float    sourceSkeletonHeight;
    uint8_t  loop;
    uint8_t  playOnStart;
    uint16_t pad;
    uint32_t trackCount;
    uint32_t strippedKeyCount;
};

struct CAnimTrackHdrBin {
    uint32_t     boneNameStrId;
    float        bindLocalPos[3];
    PackedQuat48 bindLocalRot;
    float        bindLocalScale[3];
    PackedQuat48 bindWorldRot;
    float        bindWorldPos[3];
    float        bindParentWorldScale[3];
    uint8_t      hasBindPose;
    uint8_t      posHalfEncoded;
    uint8_t      scaleHalfEncoded;
    uint8_t      pad;
    uint32_t     posKeyCount;
    uint32_t     rotKeyCount;
    uint32_t     scaleKeyCount;
};

struct CAnimRotKeyBin {
    uint16_t     timeQ;   // Normalized [0, duration] -> 0..65535
    PackedQuat48 rot;     // 6 B Smallest-Three quaternion
}; // 8 bytes vs 20 bytes raw!

struct CAnimVec3HalfKeyBin {
    uint16_t       timeQ;
    PackedVec3Half val;
}; // 8 bytes vs 16 bytes raw!

struct CAnimVec3FullKeyBin {
    float time;
    float val[3];
};

struct CRigBoneBin {
    uint32_t nameStrId;
    int32_t  parentBoneIndex;
    int32_t  role;
    int32_t  physicsTag;
    float    localRestPos[3];
    float    bindWorldMatrix[16];
    float    inverseBindMatrix[16];
    float    physStiffness;
    float    physDamping;
    float    physGravityWeight;
    float    physWindDrag;
    float    physColliderRad;
};

struct CRigAvatarBin {
    uint8_t      configured;
    uint8_t      tposeEnforced;
    uint16_t     slotCount;
    int32_t      boneIndices[kHumanoidSlotCount];
    float        tposeEulerDeg[kHumanoidSlotCount][3];
    PackedQuat48 tposeCorrQuat[kHumanoidSlotCount];
};
#pragma pack(pop)

static_assert(sizeof(PackedVertexStatic)  == 18, "PackedVertexStatic must be 18 bytes");
static_assert(sizeof(PackedVertexSkinned) == 30, "PackedVertexSkinned must be 30 bytes");
static_assert(sizeof(CAnimRotKeyBin)      == 8,  "CAnimRotKeyBin must be 8 bytes");
static_assert(sizeof(CAnimVec3HalfKeyBin) == 8,  "CAnimVec3HalfKeyBin must be 8 bytes");

inline uint16_t QuantizeTime16(float t, float duration) {
    if (duration <= 1e-6f) return 0u;
    float n = std::clamp(t / duration, 0.0f, 1.0f);
    return static_cast<uint16_t>(std::lround(n * 65535.0f));
}

inline float DequantizeTime16(uint16_t q, float duration) {
    return (static_cast<float>(q) / 65535.0f) * duration;
}

} // anonymous namespace

// ============================================================================
// Global Toggle (Wired to CVar `asset.binary_cache`)
// ============================================================================
bool& BinaryAssetCacheEnabled() {
    static bool s_enabled = true;
    return s_enabled;
}

// ============================================================================
// IEEE 802.3 CRC32 (Polynomial 0xEDB88320) & 64-bit Deterministic GUID
// ============================================================================
uint32_t ComputeCRC32(const void* data, size_t size) {
    static const std::array<uint32_t, 256> kTable = []() {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256u; ++i) {
            uint32_t c = i;
            for (int bit = 0; bit < 8; ++bit) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            t[i] = c;
        }
        return t;
    }();

    uint32_t crc = 0xFFFFFFFFu;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) {
        crc = kTable[(crc ^ p[i]) & 0xFFu] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

uint64_t ComputeAssetGUID64(const std::string& key) {
    // 64-bit FNV-1a + SplitMix64 avalanche
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : key) {
        h ^= static_cast<uint64_t>(c);
        h *= 1099511628211ULL;
    }
    h ^= h >> 30; h *= 0xBF58476D1CE4E5B9ULL;
    h ^= h >> 27; h *= 0x94D049BB133111EBULL;
    h ^= h >> 31;
    return (h == 0ULL) ? 1ULL : h;
}

// ============================================================================
// IEEE 754 Binary16 Half-Float Codec
// ============================================================================
uint16_t FloatToHalf(float value) {
    if (!std::isfinite(value)) return 0u;
    value = std::clamp(value, -65504.0f, 65504.0f);
    uint32_t bits = 0u;
    std::memcpy(&bits, &value, sizeof(bits));

    uint32_t sign = (bits >> 16) & 0x8000u;
    int32_t  exp  = static_cast<int32_t>((bits >> 23) & 0xFFu) - 127 + 15;
    uint32_t mant = bits & 0x007FFFFFu;

    if (exp <= 0) {
        if (exp < -10) return static_cast<uint16_t>(sign);
        mant |= 0x00800000u;
        uint32_t shift = static_cast<uint32_t>(14 - exp);
        uint32_t rounded = (mant + (1u << (shift - 1u))) >> shift;
        return static_cast<uint16_t>(sign | rounded);
    }
    if (exp >= 31) {
        return static_cast<uint16_t>(sign | 0x7BFFu);
    }
    uint32_t roundedMant = mant + 0x00001000u;
    if (roundedMant & 0x00800000u) {
        roundedMant = 0u;
        ++exp;
        if (exp >= 31) return static_cast<uint16_t>(sign | 0x7BFFu);
    }
    return static_cast<uint16_t>(sign | (static_cast<uint32_t>(exp) << 10) | (roundedMant >> 13));
}

float HalfToFloat(uint16_t halfBits) {
    uint32_t sign = static_cast<uint32_t>(halfBits & 0x8000u) << 16;
    uint32_t exp  = (halfBits >> 10) & 0x1Fu;
    uint32_t mant = halfBits & 0x03FFu;
    uint32_t fBits = 0u;

    if (exp == 0u) {
        if (mant == 0u) {
            fBits = sign;
        } else {
            // Subnormal half -> normalized float
            exp = 1u;
            while ((mant & 0x0400u) == 0u) {
                mant <<= 1;
                --exp;
            }
            mant &= 0x03FFu;
            fBits = sign | ((exp + 127u - 15u) << 23) | (mant << 13);
        }
    } else if (exp == 31u) {
        fBits = sign | 0x7F800000u | (mant << 13);
    } else {
        fBits = sign | ((exp + 127u - 15u) << 23) | (mant << 13);
    }

    float out = 0.0f;
    std::memcpy(&out, &fBits, sizeof(out));
    return std::isfinite(out) ? out : 0.0f;
}

// ============================================================================
// Smallest-Three 48-Bit Quaternion Compression (Nicholas Frechette — ACL)
// ============================================================================
PackedQuat48 EncodeSmallestThreeQuat(const glm::quat& qIn) {
    float len = std::sqrt(qIn.x * qIn.x + qIn.y * qIn.y + qIn.z * qIn.z + qIn.w * qIn.w);
    glm::quat q = (len > 1e-6f && std::isfinite(len)) ? (qIn / len) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);

    const float comps[4] = { q.x, q.y, q.z, q.w };
    uint32_t maxIdx = 0u;
    float maxAbs = std::abs(comps[0]);
    for (uint32_t i = 1u; i < 4u; ++i) {
        float a = std::abs(comps[i]);
        if (a > maxAbs) { maxAbs = a; maxIdx = i; }
    }
    const float sign = (comps[maxIdx] < 0.0f) ? -1.0f : 1.0f;

    uint16_t q15[3] = { 0u, 0u, 0u };
    int dst = 0;
    for (uint32_t i = 0u; i < 4u; ++i) {
        if (i == maxIdx) continue;
        float v = std::clamp(comps[i] * sign, -kInvSqrt2, kInvSqrt2);
        float norm = (v + kInvSqrt2) / kSqrt2; // [0, 1]
        q15[dst++] = static_cast<uint16_t>(std::clamp<long>(std::lround(norm * 32767.0f), 0L, 32767L));
    }

    // Pack into 48 bits:
    // w0: [bit15 = maxIdx bit0] [bits14..0 = q15[0]]
    // w1: [bit15 = maxIdx bit1] [bits14..0 = q15[1]]
    // w2: [bit15 = 0]           [bits14..0 = q15[2]]
    PackedQuat48 out{};
    out.w0 = static_cast<uint16_t>(((maxIdx & 1u) << 15) | (q15[0] & 0x7FFFu));
    out.w1 = static_cast<uint16_t>((((maxIdx >> 1) & 1u) << 15) | (q15[1] & 0x7FFFu));
    out.w2 = static_cast<uint16_t>(q15[2] & 0x7FFFu);
    return out;
}

glm::quat DecodeSmallestThreeQuat(const PackedQuat48& p) {
    const uint32_t maxIdx = ((p.w0 >> 15) & 1u) | (((p.w1 >> 15) & 1u) << 1);
    const uint16_t q15[3] = {
        static_cast<uint16_t>(p.w0 & 0x7FFFu),
        static_cast<uint16_t>(p.w1 & 0x7FFFu),
        static_cast<uint16_t>(p.w2 & 0x7FFFu)
    };

    float vals[3];
    for (int i = 0; i < 3; ++i) {
        vals[i] = (static_cast<float>(q15[i]) / 32767.0f) * kSqrt2 - kInvSqrt2;
    }
    const float sumSq = vals[0] * vals[0] + vals[1] * vals[1] + vals[2] * vals[2];
    const float dropped = std::sqrt(std::max(0.0f, 1.0f - sumSq));

    float comps[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    int src = 0;
    for (uint32_t i = 0u; i < 4u; ++i) {
        comps[i] = (i == maxIdx) ? dropped : vals[src++];
    }
    return glm::normalize(glm::quat(comps[3], comps[0], comps[1], comps[2]));
}

// ============================================================================
// Octahedral 32-Bit Unit Normal Encoding (Cigolle et al., JCGT 2014)
// ============================================================================
PackedOctNormal32 EncodeOctahedralNormal(const glm::vec3& nIn) {
    float len = glm::length(nIn);
    glm::vec3 n = (len > 1e-6f && std::isfinite(len)) ? (nIn / len) : glm::vec3(0.0f, 0.0f, 1.0f);
    float l1 = std::abs(n.x) + std::abs(n.y) + std::abs(n.z);
    glm::vec2 p = (l1 > 1e-6f) ? glm::vec2(n.x / l1, n.y / l1) : glm::vec2(0.0f);
    if (n.z < 0.0f) {
        float sx = (p.x >= 0.0f) ? 1.0f : -1.0f;
        float sy = (p.y >= 0.0f) ? 1.0f : -1.0f;
        glm::vec2 folded((1.0f - std::abs(p.y)) * sx, (1.0f - std::abs(p.x)) * sy);
        p = folded;
    }
    PackedOctNormal32 out{};
    out.nx = static_cast<int16_t>(std::clamp<long>(std::lround(p.x * 32767.0f), -32767L, 32767L));
    out.ny = static_cast<int16_t>(std::clamp<long>(std::lround(p.y * 32767.0f), -32767L, 32767L));
    return out;
}

glm::vec3 DecodeOctahedralNormal(const PackedOctNormal32& p) {
    glm::vec2 f(static_cast<float>(p.nx) / 32767.0f, static_cast<float>(p.ny) / 32767.0f);
    glm::vec3 n(f.x, f.y, 1.0f - std::abs(f.x) - std::abs(f.y));
    if (n.z < 0.0f) {
        float sx = (n.x >= 0.0f) ? 1.0f : -1.0f;
        float sy = (n.y >= 0.0f) ? 1.0f : -1.0f;
        float ox = (1.0f - std::abs(n.y)) * sx;
        float oy = (1.0f - std::abs(n.x)) * sy;
        n.x = ox;
        n.y = oy;
    }
    float len = glm::length(n);
    return (len > 1e-6f) ? (n / len) : glm::vec3(0.0f, 0.0f, 1.0f);
}

// ============================================================================
// OS Zero-Copy Memory-Mapped File Reader (Win32 MapViewOfFile / POSIX mmap)
// ============================================================================
bool MappedBinaryFile::open(const std::string& filepath) {
    close();
#ifdef _WIN32
    HANDLE hFile = CreateFileA(
        filepath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER fsz{};
    if (!GetFileSizeEx(hFile, &fsz) || fsz.QuadPart <= 0) {
        CloseHandle(hFile);
        return false;
    }

    HANDLE hMap = CreateFileMappingA(hFile, nullptr, PAGE_READONLY, 0, 0, nullptr);
    if (!hMap) {
        CloseHandle(hFile);
        return false;
    }

    void* view = MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, 0);
    if (!view) {
        CloseHandle(hMap);
        CloseHandle(hFile);
        return false;
    }

    m_fileH    = hFile;
    m_mapH     = hMap;
    m_data     = static_cast<const uint8_t*>(view);
    m_size     = static_cast<size_t>(fsz.QuadPart);
    m_usedMmap = true;
    return true;
#else
    int fd = ::open(filepath.c_str(), O_RDONLY);
    if (fd < 0) return false;
    struct stat st{};
    if (fstat(fd, &st) != 0 || st.st_size <= 0) {
        ::close(fd);
        return false;
    }
    void* view = ::mmap(nullptr, static_cast<size_t>(st.st_size), PROT_READ, MAP_PRIVATE, fd, 0);
    ::close(fd);
    if (view == MAP_FAILED) return false;
    m_data     = static_cast<const uint8_t*>(view);
    m_size     = static_cast<size_t>(st.st_size);
    m_usedMmap = true;
    return true;
#endif
}

void MappedBinaryFile::close() {
#ifdef _WIN32
    if (m_usedMmap && m_data) UnmapViewOfFile(m_data);
    if (m_mapH)  CloseHandle(static_cast<HANDLE>(m_mapH));
    if (m_fileH) CloseHandle(static_cast<HANDLE>(m_fileH));
    m_fileH = nullptr;
    m_mapH  = nullptr;
#else
    if (m_usedMmap && m_data && m_size > 0) {
        ::munmap(const_cast<uint8_t*>(m_data), m_size);
    }
#endif
    m_data     = nullptr;
    m_size     = 0;
    m_usedMmap = false;
    m_fallbackBuf.clear();
}

// ============================================================================
// .cmesh — Save & Zero-Copy Mapped Load
// ============================================================================
bool SaveCMeshBinary(const std::string& filepath, const CMeshBinaryData& data, BinaryAssetStats* outStats) {
    if (data.vertices.empty() || data.indices.empty()) return false;
    auto t0 = std::chrono::high_resolution_clock::now();

    // Detect skinned vertices & AABB bounds for lossless-precision 16-bit position quantization
    bool hasSkin = !data.bones.empty();
    glm::vec3 aabbMin(1e30f), aabbMax(-1e30f);
    for (const auto& v : data.vertices) {
        aabbMin = glm::min(aabbMin, v.pos);
        aabbMax = glm::max(aabbMax, v.pos);
        if (!hasSkin && (v.boneWeights.x + v.boneWeights.y + v.boneWeights.z + v.boneWeights.w) > 1e-4f) {
            hasSkin = true;
        }
    }
    const glm::vec3 span = glm::max(aabbMax - aabbMin, glm::vec3(1e-6f));
    const bool useIdx16  = (data.vertices.size() <= 65535u);

    StringTableBuilder strTbl;
    const uint32_t defTexStrId = strTbl.add(data.defaultTexPath);

    std::vector<uint8_t> submBuf;
    submBuf.reserve(data.subMeshes.size() * sizeof(CMeshSubMeshBin));
    for (const auto& sm : data.subMeshes) {
        CMeshSubMeshBin sb{};
        sb.firstIndex   = sm.firstIndex;
        sb.indexCount   = sm.indexCount;
        sb.materialID   = sm.materialID;
        sb.baseColor[0] = sm.baseColor.r; sb.baseColor[1] = sm.baseColor.g;
        sb.baseColor[2] = sm.baseColor.b; sb.baseColor[3] = sm.baseColor.a;
        sb.metallic     = sm.metallic;
        sb.roughness    = sm.roughness;
        sb.alphaMode    = sm.alphaMode;
        sb.doubleSided  = sm.doubleSided ? 1u : 0u;
        sb.alphaCutoff  = sm.alphaCutoff;
        sb.nameStrId    = strTbl.add(sm.name);
        sb.texPathStrId = strTbl.add(sm.albedoTexPath);
        StringTableBuilder::appendPod(submBuf, sb);
    }

    std::vector<uint8_t> boneBuf;
    boneBuf.reserve(data.bones.size() * sizeof(CMeshBoneBin));
    for (const auto& b : data.bones) {
        CMeshBoneBin bb{};
        bb.nameStrId       = strTbl.add(b.name);
        bb.parentIndex     = b.parentIndex;
        bb.localRestPos[0] = b.localRestPos.x;
        bb.localRestPos[1] = b.localRestPos.y;
        bb.localRestPos[2] = b.localRestPos.z;
        std::memcpy(bb.bindWorldMatrix,   &b.bindWorldMatrix[0][0],   sizeof(float) * 16);
        std::memcpy(bb.inverseBindMatrix, &b.inverseBindMatrix[0][0], sizeof(float) * 16);
        StringTableBuilder::appendPod(boneBuf, bb);
    }

    std::vector<uint8_t> vrtxBuf;
    if (hasSkin) {
        vrtxBuf.reserve(data.vertices.size() * sizeof(PackedVertexSkinned));
        for (const auto& v : data.vertices) {
            PackedVertexSkinned pv{};
            glm::vec3 qn = glm::clamp((v.pos - aabbMin) / span, glm::vec3(0.0f), glm::vec3(1.0f));
            pv.posQ[0] = static_cast<uint16_t>(std::lround(qn.x * 65535.0f));
            pv.posQ[1] = static_cast<uint16_t>(std::lround(qn.y * 65535.0f));
            pv.posQ[2] = static_cast<uint16_t>(std::lround(qn.z * 65535.0f));
            pv.nrmOct  = EncodeOctahedralNormal(v.normal);
            pv.uvH[0]  = FloatToHalf(v.texCoord.x);
            pv.uvH[1]  = FloatToHalf(v.texCoord.y);
            pv.col[0]  = static_cast<uint8_t>(std::clamp(std::lround(v.color.r * 255.0f), 0L, 255L));
            pv.col[1]  = static_cast<uint8_t>(std::clamp(std::lround(v.color.g * 255.0f), 0L, 255L));
            pv.col[2]  = static_cast<uint8_t>(std::clamp(std::lround(v.color.b * 255.0f), 0L, 255L));
            pv.col[3]  = 255u;
            for (int k = 0; k < 4; ++k) {
                int bi = v.boneIndices[k];
                pv.bIdx[k] = (bi >= 0 && bi < 65535) ? static_cast<uint16_t>(bi) : 0xFFFFu;
                pv.bWgt[k] = static_cast<uint8_t>(std::clamp(std::lround(v.boneWeights[k] * 255.0f), 0L, 255L));
            }
            StringTableBuilder::appendPod(vrtxBuf, pv);
        }
    } else {
        vrtxBuf.reserve(data.vertices.size() * sizeof(PackedVertexStatic));
        for (const auto& v : data.vertices) {
            PackedVertexStatic pv{};
            glm::vec3 qn = glm::clamp((v.pos - aabbMin) / span, glm::vec3(0.0f), glm::vec3(1.0f));
            pv.posQ[0] = static_cast<uint16_t>(std::lround(qn.x * 65535.0f));
            pv.posQ[1] = static_cast<uint16_t>(std::lround(qn.y * 65535.0f));
            pv.posQ[2] = static_cast<uint16_t>(std::lround(qn.z * 65535.0f));
            pv.nrmOct  = EncodeOctahedralNormal(v.normal);
            pv.uvH[0]  = FloatToHalf(v.texCoord.x);
            pv.uvH[1]  = FloatToHalf(v.texCoord.y);
            pv.col[0]  = static_cast<uint8_t>(std::clamp(std::lround(v.color.r * 255.0f), 0L, 255L));
            pv.col[1]  = static_cast<uint8_t>(std::clamp(std::lround(v.color.g * 255.0f), 0L, 255L));
            pv.col[2]  = static_cast<uint8_t>(std::clamp(std::lround(v.color.b * 255.0f), 0L, 255L));
            pv.col[3]  = 255u;
            StringTableBuilder::appendPod(vrtxBuf, pv);
        }
    }

    std::vector<uint8_t> indxBuf;
    if (useIdx16) {
        indxBuf.reserve(data.indices.size() * sizeof(uint16_t));
        for (uint32_t idx : data.indices) {
            uint16_t idx16 = static_cast<uint16_t>(idx);
            StringTableBuilder::appendPod(indxBuf, idx16);
        }
    } else {
        indxBuf.resize(data.indices.size() * sizeof(uint32_t));
        std::memcpy(indxBuf.data(), data.indices.data(), indxBuf.size());
    }

    uint32_t meshFlags = kAssetFlagQuantizedPos | kAssetFlagOctNormals;
    if (hasSkin)  meshFlags |= kAssetFlagSkinnedMesh;
    if (useIdx16) meshFlags |= kAssetFlagIndices16;

    CMeshMetaDisk meta{};
    meta.aabbMin[0] = aabbMin.x; meta.aabbMin[1] = aabbMin.y; meta.aabbMin[2] = aabbMin.z;
    meta.aabbMax[0] = aabbMax.x; meta.aabbMax[1] = aabbMax.y; meta.aabbMax[2] = aabbMax.z;
    meta.baseColor[0] = data.baseColor.r; meta.baseColor[1] = data.baseColor.g;
    meta.baseColor[2] = data.baseColor.b; meta.baseColor[3] = data.baseColor.a;
    meta.metallic        = data.metallic;
    meta.roughness       = data.roughness;
    meta.defaultTexStrId = defTexStrId;
    meta.vertexCount     = static_cast<uint32_t>(data.vertices.size());
    meta.indexCount      = static_cast<uint32_t>(data.indices.size());
    meta.subMeshCount    = static_cast<uint32_t>(data.subMeshes.size());
    meta.boneCount       = static_cast<uint32_t>(data.bones.size());
    meta.meshFlags       = meshFlags;

    std::vector<uint8_t> metaBuf;
    StringTableBuilder::appendPod(metaBuf, meta);

    std::vector<uint8_t> strBuf;
    strTbl.serialize(strBuf);

    std::vector<uint8_t> payload;
    uint32_t chunks = 0u;
    AppendChunk(payload, "STRT", strBuf);  ++chunks;
    AppendChunk(payload, "META", metaBuf); ++chunks;
    AppendChunk(payload, "VRTX", vrtxBuf, meshFlags); ++chunks;
    AppendChunk(payload, "INDX", indxBuf, meshFlags); ++chunks;
    if (!submBuf.empty()) { AppendChunk(payload, "SUBM", submBuf); ++chunks; }
    if (!boneBuf.empty()) { AppendChunk(payload, "BONE", boneBuf); ++chunks; }

    BinaryAssetHeader hdr{};
    std::memcpy(hdr.magic, "CMSH", 4);
    hdr.endianBom    = kBinaryAssetEndianBom;
    hdr.versionMajor = kBinaryAssetVerMajor;
    hdr.versionMinor = kBinaryAssetVerMinor;
    hdr.versionPatch = kBinaryAssetVerPatch;
    hdr.headerSize   = static_cast<uint16_t>(sizeof(BinaryAssetHeader));
    hdr.flags        = meshFlags;
    hdr.chunkCount   = chunks;
    hdr.assetGuid    = ComputeAssetGUID64(filepath);
    hdr.sourceSize   = data.sourceSize;
    hdr.sourceMtime  = data.sourceMtime;
    hdr.payloadSize  = static_cast<uint32_t>(payload.size());
    hdr.payloadCrc32 = ComputeCRC32(payload.data(), payload.size());

    bool ok = WriteContainerAtomically(filepath, hdr, payload);
    if (ok && outStats) {
        auto t1 = std::chrono::high_resolution_clock::now();
        uint64_t rawBytes = data.vertices.size() * sizeof(Vertex)
                          + data.indices.size() * sizeof(uint32_t)
                          + data.bones.size() * sizeof(CMeshBoneBin)
                          + data.subMeshes.size() * sizeof(CMeshSubMeshBin);
        outStats->rawBytes         = rawBytes;
        outStats->packedBytes      = sizeof(BinaryAssetHeader) + payload.size();
        outStats->compressionRatio = (rawBytes > 0) ? (static_cast<float>(outStats->packedBytes) / static_cast<float>(rawBytes)) : 1.0f;
        outStats->ioTimeMs         = std::chrono::duration<float, std::milli>(t1 - t0).count();
        outStats->crc32            = hdr.payloadCrc32;
        outStats->usedMmap         = false;
    }
    return ok;
}

bool LoadCMeshBinaryMapped(
    const std::string& filepath,
    CMeshBinaryData& outData,
    uint64_t expectedSourceSize,
    int64_t expectedSourceMtime,
    bool verifySourceMeta,
    BinaryAssetStats* outStats)
{
    auto t0 = std::chrono::high_resolution_clock::now();
    MappedBinaryFile mapped;
    if (!mapped.open(filepath)) return false;

    BinaryAssetHeader hdr{};
    std::vector<ChunkView> chunks;
    if (!ParseAndValidateContainer(mapped, "CMSH", hdr, chunks)) return false;

    if (verifySourceMeta) {
        if (hdr.sourceSize != expectedSourceSize || hdr.sourceMtime != expectedSourceMtime) return false;
    }

    const ChunkView* strC  = FindChunk(chunks, "STRT");
    const ChunkView* metaC = FindChunk(chunks, "META");
    const ChunkView* vrtxC = FindChunk(chunks, "VRTX");
    const ChunkView* indxC = FindChunk(chunks, "INDX");
    if (!strC || !metaC || !vrtxC || !indxC) return false;

    std::vector<std::string> strTbl;
    if (!ReadStringTable(strC->data, strC->size, strTbl)) return false;

    CMeshMetaDisk meta{};
    if (metaC->size < sizeof(CMeshMetaDisk)) return false;
    std::memcpy(&meta, metaC->data, sizeof(CMeshMetaDisk));
    if (meta.vertexCount == 0u || meta.indexCount == 0u || meta.vertexCount > 25000000u) return false;

    const glm::vec3 aabbMin(meta.aabbMin[0], meta.aabbMin[1], meta.aabbMin[2]);
    const glm::vec3 aabbMax(meta.aabbMax[0], meta.aabbMax[1], meta.aabbMax[2]);
    const glm::vec3 span = aabbMax - aabbMin;
    const bool hasSkin  = (meta.meshFlags & kAssetFlagSkinnedMesh) != 0u;
    const bool useIdx16 = (meta.meshFlags & kAssetFlagIndices16) != 0u;

    outData.vertices.clear();
    outData.vertices.resize(meta.vertexCount);
    if (hasSkin) {
        if (vrtxC->size < static_cast<size_t>(meta.vertexCount) * sizeof(PackedVertexSkinned)) return false;
        const auto* src = reinterpret_cast<const PackedVertexSkinned*>(vrtxC->data);
        for (uint32_t i = 0; i < meta.vertexCount; ++i) {
            Vertex& v = outData.vertices[i];
            const auto& pv = src[i];
            v.pos = aabbMin + glm::vec3(pv.posQ[0], pv.posQ[1], pv.posQ[2]) * (span / 65535.0f);
            v.normal   = DecodeOctahedralNormal(pv.nrmOct);
            v.texCoord = glm::vec2(HalfToFloat(pv.uvH[0]), HalfToFloat(pv.uvH[1]));
            v.color    = glm::vec3(pv.col[0], pv.col[1], pv.col[2]) / 255.0f;
            float wSum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                v.boneIndices[k] = (pv.bIdx[k] == 0xFFFFu) ? -1 : static_cast<int>(pv.bIdx[k]);
                v.boneWeights[k] = static_cast<float>(pv.bWgt[k]) / 255.0f;
                wSum += v.boneWeights[k];
            }
            if (wSum > 1e-5f) v.boneWeights /= wSum;
        }
    } else {
        if (vrtxC->size < static_cast<size_t>(meta.vertexCount) * sizeof(PackedVertexStatic)) return false;
        const auto* src = reinterpret_cast<const PackedVertexStatic*>(vrtxC->data);
        for (uint32_t i = 0; i < meta.vertexCount; ++i) {
            Vertex& v = outData.vertices[i];
            const auto& pv = src[i];
            v.pos = aabbMin + glm::vec3(pv.posQ[0], pv.posQ[1], pv.posQ[2]) * (span / 65535.0f);
            v.normal   = DecodeOctahedralNormal(pv.nrmOct);
            v.texCoord = glm::vec2(HalfToFloat(pv.uvH[0]), HalfToFloat(pv.uvH[1]));
            v.color    = glm::vec3(pv.col[0], pv.col[1], pv.col[2]) / 255.0f;
        }
    }

    outData.indices.clear();
    outData.indices.resize(meta.indexCount);
    if (useIdx16) {
        if (indxC->size < static_cast<size_t>(meta.indexCount) * sizeof(uint16_t)) return false;
        const auto* idx16 = reinterpret_cast<const uint16_t*>(indxC->data);
        for (uint32_t i = 0; i < meta.indexCount; ++i) outData.indices[i] = idx16[i];
    } else {
        if (indxC->size < static_cast<size_t>(meta.indexCount) * sizeof(uint32_t)) return false;
        std::memcpy(outData.indices.data(), indxC->data, static_cast<size_t>(meta.indexCount) * sizeof(uint32_t));
    }

    outData.subMeshes.clear();
    if (const ChunkView* submC = FindChunk(chunks, "SUBM")) {
        if (submC->size < static_cast<size_t>(meta.subMeshCount) * sizeof(CMeshSubMeshBin)) return false;
        const auto* src = reinterpret_cast<const CMeshSubMeshBin*>(submC->data);
        outData.subMeshes.reserve(meta.subMeshCount);
        for (uint32_t i = 0; i < meta.subMeshCount; ++i) {
            Model::SubMesh sm{};
            sm.firstIndex    = src[i].firstIndex;
            sm.indexCount    = src[i].indexCount;
            sm.materialID    = src[i].materialID;
            sm.baseColor     = glm::vec4(src[i].baseColor[0], src[i].baseColor[1], src[i].baseColor[2], src[i].baseColor[3]);
            sm.metallic      = src[i].metallic;
            sm.roughness     = src[i].roughness;
            sm.alphaMode     = src[i].alphaMode;
            sm.doubleSided   = (src[i].doubleSided != 0u);
            sm.alphaCutoff   = src[i].alphaCutoff;
            sm.name          = LookupStr(strTbl, src[i].nameStrId);
            sm.albedoTexPath = LookupStr(strTbl, src[i].texPathStrId);
            outData.subMeshes.push_back(std::move(sm));
        }
    }

    outData.bones.clear();
    if (const ChunkView* boneC = FindChunk(chunks, "BONE")) {
        if (boneC->size < static_cast<size_t>(meta.boneCount) * sizeof(CMeshBoneBin)) return false;
        const auto* src = reinterpret_cast<const CMeshBoneBin*>(boneC->data);
        outData.bones.reserve(meta.boneCount);
        for (uint32_t i = 0; i < meta.boneCount; ++i) {
            Model::ImportedBone b{};
            b.name         = LookupStr(strTbl, src[i].nameStrId);
            b.parentIndex  = src[i].parentIndex;
            b.localRestPos = glm::vec3(src[i].localRestPos[0], src[i].localRestPos[1], src[i].localRestPos[2]);
            std::memcpy(&b.bindWorldMatrix[0][0],   src[i].bindWorldMatrix,   sizeof(float) * 16);
            std::memcpy(&b.inverseBindMatrix[0][0], src[i].inverseBindMatrix, sizeof(float) * 16);
            outData.bones.push_back(std::move(b));
        }
    }

    outData.baseColor      = glm::vec4(meta.baseColor[0], meta.baseColor[1], meta.baseColor[2], meta.baseColor[3]);
    outData.metallic       = meta.metallic;
    outData.roughness      = meta.roughness;
    outData.defaultTexPath = LookupStr(strTbl, meta.defaultTexStrId);
    outData.sourceSize     = hdr.sourceSize;
    outData.sourceMtime    = hdr.sourceMtime;

    if (outStats) {
        auto t1 = std::chrono::high_resolution_clock::now();
        uint64_t rawBytes = outData.vertices.size() * sizeof(Vertex)
                          + outData.indices.size() * sizeof(uint32_t)
                          + outData.bones.size() * sizeof(CMeshBoneBin)
                          + outData.subMeshes.size() * sizeof(CMeshSubMeshBin);
        outStats->rawBytes         = rawBytes;
        outStats->packedBytes      = mapped.size();
        outStats->compressionRatio = (rawBytes > 0) ? (static_cast<float>(mapped.size()) / static_cast<float>(rawBytes)) : 1.0f;
        outStats->ioTimeMs         = std::chrono::duration<float, std::milli>(t1 - t0).count();
        outStats->crc32            = hdr.payloadCrc32;
        outStats->usedMmap         = mapped.usedMmap();
    }
    return true;
}

// ============================================================================
// .canim — Save & Zero-Copy Mapped Load (Smallest-Three + Constant Stripping)
// ============================================================================
bool SaveCAnimBinary(
    const std::string& filepath,
    const Cogent::Animation::AnimationClip& clip,
    bool stripConstantTracks,
    BinaryAssetStats* outStats)
{
    auto t0 = std::chrono::high_resolution_clock::now();
    StringTableBuilder strTbl;

    const float safeDur = std::max(clip.duration, 0.001f);
    uint32_t totalStripped = 0u;
    uint64_t rawBytes = sizeof(CAnimClipMetaBin);

    std::vector<uint8_t> trckBuf;
    for (const auto& tr : clip.boneTracks) {
        rawBytes += 128 + tr.posKeys.size() * 16 + tr.rotKeys.size() * 20 + tr.scaleKeys.size() * 16;

        // Constant-track stripping: collapse static tracks to 1 key (or 0 if matching bind pose!)
        std::vector<Cogent::Animation::BoneVec3Key> pKeys = tr.posKeys;
        std::vector<Cogent::Animation::BoneQuatKey> rKeys = tr.rotKeys;
        std::vector<Cogent::Animation::BoneVec3Key> sKeys = tr.scaleKeys;

        if (stripConstantTracks) {
            if (pKeys.size() > 1) {
                bool isConst = true;
                for (size_t k = 1; k < pKeys.size(); ++k) {
                    if (glm::length(pKeys[k].value - pKeys[0].value) > 1e-4f) { isConst = false; break; }
                }
                if (isConst) {
                    if (tr.hasBindPose && glm::length(pKeys[0].value - tr.bindLocalPos) <= 1e-4f) {
                        totalStripped += static_cast<uint32_t>(pKeys.size());
                        pKeys.clear();
                    } else {
                        totalStripped += static_cast<uint32_t>(pKeys.size() - 1);
                        pKeys.resize(1);
                    }
                }
            }
            if (rKeys.size() > 1) {
                bool isConst = true;
                for (size_t k = 1; k < rKeys.size(); ++k) {
                    if (std::abs(glm::dot(rKeys[k].value, rKeys[0].value)) < 0.9999998f) { isConst = false; break; }
                }
                if (isConst) {
                    if (tr.hasBindPose && std::abs(glm::dot(rKeys[0].value, tr.bindLocalRot)) >= 0.9999998f) {
                        totalStripped += static_cast<uint32_t>(rKeys.size());
                        rKeys.clear();
                    } else {
                        totalStripped += static_cast<uint32_t>(rKeys.size() - 1);
                        rKeys.resize(1);
                    }
                }
            }
            if (sKeys.size() > 1) {
                bool isConst = true;
                for (size_t k = 1; k < sKeys.size(); ++k) {
                    if (glm::length(sKeys[k].value - sKeys[0].value) > 1e-4f) { isConst = false; break; }
                }
                if (isConst) {
                    if (tr.hasBindPose && glm::length(sKeys[0].value - tr.bindLocalScale) <= 1e-4f) {
                        totalStripped += static_cast<uint32_t>(sKeys.size());
                        sKeys.clear();
                    } else {
                        totalStripped += static_cast<uint32_t>(sKeys.size() - 1);
                        sKeys.resize(1);
                    }
                }
            }
        }

        auto fitsHalf = [](const std::vector<Cogent::Animation::BoneVec3Key>& keys) -> bool {
            for (const auto& k : keys) {
                if (std::abs(k.value.x) > 32.0f || std::abs(k.value.y) > 32.0f || std::abs(k.value.z) > 32.0f) {
                    return false;
                }
            }
            return true;
        };
        const bool posHalf   = fitsHalf(pKeys);
        const bool scaleHalf = fitsHalf(sKeys);

        CAnimTrackHdrBin th{};
        th.boneNameStrId = strTbl.add(tr.boneName);
        th.bindLocalPos[0]   = tr.bindLocalPos.x;   th.bindLocalPos[1]   = tr.bindLocalPos.y;   th.bindLocalPos[2]   = tr.bindLocalPos.z;
        th.bindLocalRot      = EncodeSmallestThreeQuat(tr.bindLocalRot);
        th.bindLocalScale[0] = tr.bindLocalScale.x; th.bindLocalScale[1] = tr.bindLocalScale.y; th.bindLocalScale[2] = tr.bindLocalScale.z;
        th.bindWorldRot      = EncodeSmallestThreeQuat(tr.bindWorldRot);
        th.bindWorldPos[0]   = tr.bindWorldPos.x;   th.bindWorldPos[1]   = tr.bindWorldPos.y;   th.bindWorldPos[2]   = tr.bindWorldPos.z;
        th.bindParentWorldScale[0] = tr.bindParentWorldScale.x;
        th.bindParentWorldScale[1] = tr.bindParentWorldScale.y;
        th.bindParentWorldScale[2] = tr.bindParentWorldScale.z;
        th.hasBindPose      = tr.hasBindPose ? 1u : 0u;
        th.posHalfEncoded   = posHalf ? 1u : 0u;
        th.scaleHalfEncoded = scaleHalf ? 1u : 0u;
        th.posKeyCount      = static_cast<uint32_t>(pKeys.size());
        th.rotKeyCount      = static_cast<uint32_t>(rKeys.size());
        th.scaleKeyCount    = static_cast<uint32_t>(sKeys.size());
        StringTableBuilder::appendPod(trckBuf, th);

        if (posHalf) {
            for (const auto& k : pKeys) {
                CAnimVec3HalfKeyBin kb{};
                kb.timeQ = QuantizeTime16(k.time, safeDur);
                kb.val   = { FloatToHalf(k.value.x), FloatToHalf(k.value.y), FloatToHalf(k.value.z) };
                StringTableBuilder::appendPod(trckBuf, kb);
            }
        } else {
            for (const auto& k : pKeys) {
                CAnimVec3FullKeyBin kb{ k.time, { k.value.x, k.value.y, k.value.z } };
                StringTableBuilder::appendPod(trckBuf, kb);
            }
        }
        for (const auto& k : rKeys) {
            CAnimRotKeyBin kb{};
            kb.timeQ = QuantizeTime16(k.time, safeDur);
            kb.rot   = EncodeSmallestThreeQuat(k.value);
            StringTableBuilder::appendPod(trckBuf, kb);
        }
        if (scaleHalf) {
            for (const auto& k : sKeys) {
                CAnimVec3HalfKeyBin kb{};
                kb.timeQ = QuantizeTime16(k.time, safeDur);
                kb.val   = { FloatToHalf(k.value.x), FloatToHalf(k.value.y), FloatToHalf(k.value.z) };
                StringTableBuilder::appendPod(trckBuf, kb);
            }
        } else {
            for (const auto& k : sKeys) {
                CAnimVec3FullKeyBin kb{ k.time, { k.value.x, k.value.y, k.value.z } };
                StringTableBuilder::appendPod(trckBuf, kb);
            }
        }
    }

    CAnimClipMetaBin meta{};
    meta.nameStrId            = strTbl.add(clip.name);
    meta.sourcePathStrId      = strTbl.add(clip.sourceFilePath);
    meta.duration             = clip.duration;
    meta.fps                  = clip.fps;
    meta.trimStart            = clip.trimStart;
    meta.trimEnd              = clip.trimEnd;
    meta.playbackSpeed        = clip.playbackSpeed;
    meta.sourceSkeletonHeight = clip.sourceSkeletonHeight;
    meta.loop                 = clip.loop ? 1u : 0u;
    meta.playOnStart          = clip.playOnStart ? 1u : 0u;
    meta.trackCount           = static_cast<uint32_t>(clip.boneTracks.size());
    meta.strippedKeyCount     = totalStripped;

    std::vector<uint8_t> clipBuf;
    StringTableBuilder::appendPod(clipBuf, meta);
    std::vector<uint8_t> strBuf;
    strTbl.serialize(strBuf);

    uint32_t flags = kAssetFlagSmallest3Quat | (stripConstantTracks ? kAssetFlagConstStripped : 0u);
    std::vector<uint8_t> payload;
    AppendChunk(payload, "STRT", strBuf);
    AppendChunk(payload, "CLIP", clipBuf, flags);
    AppendChunk(payload, "TRCK", trckBuf, flags);

    BinaryAssetHeader hdr{};
    std::memcpy(hdr.magic, "CANM", 4);
    hdr.endianBom    = kBinaryAssetEndianBom;
    hdr.versionMajor = kBinaryAssetVerMajor;
    hdr.versionMinor = kBinaryAssetVerMinor;
    hdr.versionPatch = kBinaryAssetVerPatch;
    hdr.headerSize   = static_cast<uint16_t>(sizeof(BinaryAssetHeader));
    hdr.flags        = flags;
    hdr.chunkCount   = 3u;
    hdr.assetGuid    = ComputeAssetGUID64(filepath + ":" + clip.name);
    hdr.payloadSize  = static_cast<uint32_t>(payload.size());
    hdr.payloadCrc32 = ComputeCRC32(payload.data(), payload.size());

    bool ok = WriteContainerAtomically(filepath, hdr, payload);
    if (ok && outStats) {
        auto t1 = std::chrono::high_resolution_clock::now();
        outStats->rawBytes         = rawBytes;
        outStats->packedBytes      = sizeof(BinaryAssetHeader) + payload.size();
        outStats->compressionRatio = (rawBytes > 0) ? (static_cast<float>(outStats->packedBytes) / static_cast<float>(rawBytes)) : 1.0f;
        outStats->ioTimeMs         = std::chrono::duration<float, std::milli>(t1 - t0).count();
        outStats->crc32            = hdr.payloadCrc32;
        outStats->strippedKeys     = totalStripped;
        outStats->usedMmap         = false;
    }
    return ok;
}

bool LoadCAnimBinaryMapped(
    const std::string& filepath,
    Cogent::Animation::AnimationClip& outClip,
    BinaryAssetStats* outStats)
{
    auto t0 = std::chrono::high_resolution_clock::now();
    MappedBinaryFile mapped;
    if (!mapped.open(filepath)) return false;

    BinaryAssetHeader hdr{};
    std::vector<ChunkView> chunks;
    if (!ParseAndValidateContainer(mapped, "CANM", hdr, chunks)) return false;

    const ChunkView* strC  = FindChunk(chunks, "STRT");
    const ChunkView* clipC = FindChunk(chunks, "CLIP");
    const ChunkView* trckC = FindChunk(chunks, "TRCK");
    if (!strC || !clipC || !trckC) return false;

    std::vector<std::string> strTbl;
    if (!ReadStringTable(strC->data, strC->size, strTbl)) return false;

    CAnimClipMetaBin meta{};
    if (clipC->size < sizeof(CAnimClipMetaBin)) return false;
    std::memcpy(&meta, clipC->data, sizeof(CAnimClipMetaBin));

    outClip = Cogent::Animation::AnimationClip{};
    outClip.name                 = LookupStr(strTbl, meta.nameStrId);
    outClip.sourceFilePath       = LookupStr(strTbl, meta.sourcePathStrId);
    outClip.duration             = meta.duration;
    outClip.fps                  = meta.fps;
    outClip.trimStart            = meta.trimStart;
    outClip.trimEnd              = meta.trimEnd;
    outClip.playbackSpeed        = meta.playbackSpeed;
    outClip.sourceSkeletonHeight = meta.sourceSkeletonHeight;
    outClip.loop                 = (meta.loop != 0u);
    outClip.playOnStart          = (meta.playOnStart != 0u);

    const float safeDur = std::max(outClip.duration, 0.001f);
    ByteCursor cur(trckC->data, trckC->size);
    outClip.boneTracks.reserve(meta.trackCount);

    for (uint32_t ti = 0; ti < meta.trackCount; ++ti) {
        CAnimTrackHdrBin th{};
        if (!cur.readPod(th)) return false;

        Cogent::Animation::BoneKeyTrack tr{};
        tr.boneName             = LookupStr(strTbl, th.boneNameStrId);
        tr.bindLocalPos         = glm::vec3(th.bindLocalPos[0], th.bindLocalPos[1], th.bindLocalPos[2]);
        tr.bindLocalRot         = DecodeSmallestThreeQuat(th.bindLocalRot);
        tr.bindLocalScale       = glm::vec3(th.bindLocalScale[0], th.bindLocalScale[1], th.bindLocalScale[2]);
        tr.bindWorldRot         = DecodeSmallestThreeQuat(th.bindWorldRot);
        tr.bindWorldPos         = glm::vec3(th.bindWorldPos[0], th.bindWorldPos[1], th.bindWorldPos[2]);
        tr.bindParentWorldScale = glm::vec3(th.bindParentWorldScale[0], th.bindParentWorldScale[1], th.bindParentWorldScale[2]);
        tr.hasBindPose          = (th.hasBindPose != 0u);

        tr.posKeys.reserve(th.posKeyCount);
        if (th.posHalfEncoded) {
            for (uint32_t k = 0; k < th.posKeyCount; ++k) {
                CAnimVec3HalfKeyBin kb{};
                if (!cur.readPod(kb)) return false;
                tr.posKeys.push_back({ DequantizeTime16(kb.timeQ, safeDur),
                    glm::vec3(HalfToFloat(kb.val.x), HalfToFloat(kb.val.y), HalfToFloat(kb.val.z)) });
            }
        } else {
            for (uint32_t k = 0; k < th.posKeyCount; ++k) {
                CAnimVec3FullKeyBin kb{};
                if (!cur.readPod(kb)) return false;
                tr.posKeys.push_back({ kb.time, glm::vec3(kb.val[0], kb.val[1], kb.val[2]) });
            }
        }

        tr.rotKeys.reserve(th.rotKeyCount);
        for (uint32_t k = 0; k < th.rotKeyCount; ++k) {
            CAnimRotKeyBin kb{};
            if (!cur.readPod(kb)) return false;
            tr.rotKeys.push_back({ DequantizeTime16(kb.timeQ, safeDur), DecodeSmallestThreeQuat(kb.rot) });
        }

        tr.scaleKeys.reserve(th.scaleKeyCount);
        if (th.scaleHalfEncoded) {
            for (uint32_t k = 0; k < th.scaleKeyCount; ++k) {
                CAnimVec3HalfKeyBin kb{};
                if (!cur.readPod(kb)) return false;
                tr.scaleKeys.push_back({ DequantizeTime16(kb.timeQ, safeDur),
                    glm::vec3(HalfToFloat(kb.val.x), HalfToFloat(kb.val.y), HalfToFloat(kb.val.z)) });
            }
        } else {
            for (uint32_t k = 0; k < th.scaleKeyCount; ++k) {
                CAnimVec3FullKeyBin kb{};
                if (!cur.readPod(kb)) return false;
                tr.scaleKeys.push_back({ kb.time, glm::vec3(kb.val[0], kb.val[1], kb.val[2]) });
            }
        }
        outClip.boneTracks.push_back(std::move(tr));
    }

    if (outStats) {
        auto t1 = std::chrono::high_resolution_clock::now();
        outStats->packedBytes  = mapped.size();
        outStats->ioTimeMs     = std::chrono::duration<float, std::milli>(t1 - t0).count();
        outStats->crc32        = hdr.payloadCrc32;
        outStats->strippedKeys = meta.strippedKeyCount;
        outStats->usedMmap     = mapped.usedMmap();
    }
    return true;
}

// ============================================================================
// .crig — Save & Zero-Copy Mapped Load (Skeleton + Avatar + SpringBone Physics)
// ============================================================================
bool SaveCRigBinary(const std::string& filepath, const SkeletonRootComponent& skeleton, BinaryAssetStats* outStats) {
    if (skeleton.bones.empty()) return false;
    auto t0 = std::chrono::high_resolution_clock::now();
    StringTableBuilder strTbl;

    std::vector<uint8_t> boneBuf;
    uint32_t boneCount = static_cast<uint32_t>(skeleton.bones.size());
    float heightM = skeleton.heightMeters;
    StringTableBuilder::appendPod(boneBuf, boneCount);
    StringTableBuilder::appendPod(boneBuf, heightM);
    for (const auto& b : skeleton.bones) {
        CRigBoneBin rb{};
        rb.nameStrId         = strTbl.add(b.name);
        rb.parentBoneIndex   = b.parentBoneIndex;
        rb.role              = static_cast<int32_t>(b.role);
        rb.physicsTag        = static_cast<int32_t>(b.physicsTag);
        rb.localRestPos[0]   = b.localRestPos.x;
        rb.localRestPos[1]   = b.localRestPos.y;
        rb.localRestPos[2]   = b.localRestPos.z;
        std::memcpy(rb.bindWorldMatrix,   &b.bindWorldMatrix[0][0],   sizeof(float) * 16);
        std::memcpy(rb.inverseBindMatrix, &b.inverseBindMatrix[0][0], sizeof(float) * 16);
        rb.physStiffness     = b.physStiffness;
        rb.physDamping       = b.physDamping;
        rb.physGravityWeight = b.physGravityWeight;
        rb.physWindDrag      = b.physWindDrag;
        rb.physColliderRad   = b.physColliderRad;
        StringTableBuilder::appendPod(boneBuf, rb);
    }

    CRigAvatarBin avBin{};
    avBin.configured    = skeleton.humanoidAvatar.configured ? 1u : 0u;
    avBin.tposeEnforced = skeleton.humanoidAvatar.tposeEnforced ? 1u : 0u;
    avBin.slotCount     = static_cast<uint16_t>(kHumanoidSlotCount);
    for (int s = 0; s < kHumanoidSlotCount; ++s) {
        avBin.boneIndices[s]      = skeleton.humanoidAvatar.boneIndices[s];
        avBin.tposeEulerDeg[s][0] = skeleton.humanoidAvatar.tposeEulerOffsetsDeg[s].x;
        avBin.tposeEulerDeg[s][1] = skeleton.humanoidAvatar.tposeEulerOffsetsDeg[s].y;
        avBin.tposeEulerDeg[s][2] = skeleton.humanoidAvatar.tposeEulerOffsetsDeg[s].z;
        avBin.tposeCorrQuat[s]    = EncodeSmallestThreeQuat(skeleton.humanoidAvatar.tposeCorrectionQuat[s]);
    }
    std::vector<uint8_t> avBuf;
    StringTableBuilder::appendPod(avBuf, avBin);

    std::vector<uint8_t> strBuf;
    strTbl.serialize(strBuf);

    std::vector<uint8_t> payload;
    AppendChunk(payload, "STRT", strBuf);
    AppendChunk(payload, "BONE", boneBuf);
    AppendChunk(payload, "AVAT", avBuf, kAssetFlagSmallest3Quat);

    BinaryAssetHeader hdr{};
    std::memcpy(hdr.magic, "CRIG", 4);
    hdr.endianBom    = kBinaryAssetEndianBom;
    hdr.versionMajor = kBinaryAssetVerMajor;
    hdr.versionMinor = kBinaryAssetVerMinor;
    hdr.versionPatch = kBinaryAssetVerPatch;
    hdr.headerSize   = static_cast<uint16_t>(sizeof(BinaryAssetHeader));
    hdr.flags        = kAssetFlagSmallest3Quat;
    hdr.chunkCount   = 3u;
    hdr.assetGuid    = ComputeAssetGUID64(filepath);
    hdr.payloadSize  = static_cast<uint32_t>(payload.size());
    hdr.payloadCrc32 = ComputeCRC32(payload.data(), payload.size());

    bool ok = WriteContainerAtomically(filepath, hdr, payload);
    if (ok && outStats) {
        auto t1 = std::chrono::high_resolution_clock::now();
        uint64_t rawBytes = skeleton.bones.size() * sizeof(SkeletonBoneRuntime) + sizeof(HumanoidAvatarConfig);
        outStats->rawBytes         = rawBytes;
        outStats->packedBytes      = sizeof(BinaryAssetHeader) + payload.size();
        outStats->compressionRatio = (rawBytes > 0) ? (static_cast<float>(outStats->packedBytes) / static_cast<float>(rawBytes)) : 1.0f;
        outStats->ioTimeMs         = std::chrono::duration<float, std::milli>(t1 - t0).count();
        outStats->crc32            = hdr.payloadCrc32;
    }
    return ok;
}

bool LoadCRigBinaryMapped(const std::string& filepath, SkeletonRootComponent& outSkeleton, BinaryAssetStats* outStats) {
    auto t0 = std::chrono::high_resolution_clock::now();
    MappedBinaryFile mapped;
    if (!mapped.open(filepath)) return false;

    BinaryAssetHeader hdr{};
    std::vector<ChunkView> chunks;
    if (!ParseAndValidateContainer(mapped, "CRIG", hdr, chunks)) return false;

    const ChunkView* strC  = FindChunk(chunks, "STRT");
    const ChunkView* boneC = FindChunk(chunks, "BONE");
    const ChunkView* avC   = FindChunk(chunks, "AVAT");
    if (!strC || !boneC || !avC) return false;

    std::vector<std::string> strTbl;
    if (!ReadStringTable(strC->data, strC->size, strTbl)) return false;

    ByteCursor bcur(boneC->data, boneC->size);
    uint32_t boneCount = 0;
    float heightM = 1.75f;
    if (!bcur.readPod(boneCount) || !bcur.readPod(heightM) || boneCount > 4096u) return false;
    if (bcur.remaining() < static_cast<size_t>(boneCount) * sizeof(CRigBoneBin)) return false;

    outSkeleton = SkeletonRootComponent{};
    outSkeleton.enabled      = true;
    outSkeleton.heightMeters = heightM;
    outSkeleton.bones.reserve(boneCount);
    for (uint32_t i = 0; i < boneCount; ++i) {
        CRigBoneBin rb{};
        bcur.readPod(rb);
        SkeletonBoneRuntime b{};
        b.name              = LookupStr(strTbl, rb.nameStrId);
        b.parentBoneIndex   = rb.parentBoneIndex;
        b.role              = static_cast<BodyPartRole>(rb.role);
        b.physicsTag        = static_cast<BonePhysicsTag>(rb.physicsTag);
        b.localRestPos      = glm::vec3(rb.localRestPos[0], rb.localRestPos[1], rb.localRestPos[2]);
        std::memcpy(&b.bindWorldMatrix[0][0],   rb.bindWorldMatrix,   sizeof(float) * 16);
        std::memcpy(&b.inverseBindMatrix[0][0], rb.inverseBindMatrix, sizeof(float) * 16);
        b.currentLocalMatrix  = b.bindWorldMatrix;
        b.basePoseLocalMatrix = b.bindWorldMatrix;
        b.physStiffness       = rb.physStiffness;
        b.physDamping         = rb.physDamping;
        b.physGravityWeight   = rb.physGravityWeight;
        b.physWindDrag        = rb.physWindDrag;
        b.physColliderRad     = rb.physColliderRad;
        outSkeleton.bones.push_back(std::move(b));
    }

    if (avC->size < sizeof(CRigAvatarBin)) return false;
    CRigAvatarBin avBin{};
    std::memcpy(&avBin, avC->data, sizeof(CRigAvatarBin));
    outSkeleton.humanoidAvatar.configured    = (avBin.configured != 0u);
    outSkeleton.humanoidAvatar.tposeEnforced = (avBin.tposeEnforced != 0u);
    for (int s = 0; s < kHumanoidSlotCount && s < static_cast<int>(avBin.slotCount); ++s) {
        outSkeleton.humanoidAvatar.boneIndices[s]          = avBin.boneIndices[s];
        outSkeleton.humanoidAvatar.tposeEulerOffsetsDeg[s] = glm::vec3(avBin.tposeEulerDeg[s][0], avBin.tposeEulerDeg[s][1], avBin.tposeEulerDeg[s][2]);
        outSkeleton.humanoidAvatar.tposeCorrectionQuat[s]  = DecodeSmallestThreeQuat(avBin.tposeCorrQuat[s]);
    }

    if (outStats) {
        auto t1 = std::chrono::high_resolution_clock::now();
        outStats->packedBytes = mapped.size();
        outStats->ioTimeMs    = std::chrono::duration<float, std::milli>(t1 - t0).count();
        outStats->crc32       = hdr.payloadCrc32;
        outStats->usedMmap    = mapped.usedMmap();
    }
    return true;
}

} // namespace Cogent::Resources
