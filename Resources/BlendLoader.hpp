#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"
#include "Model.hpp"
#include "GltfCpuLoader.hpp"

namespace Cogent::Resources {

// ============================================================================
// [FIX-122] Native Zero-Dependency Blender (.blend) SDNA/DNA1 Reader
//  - Supports Blender 2.80 -> 4.5+ without requiring blender.exe installed!
//  - Handles Uncompressed ("BLENDER") & Gzip (0x1F8B, pure C++ RFC 1951/1952)
//    + clean detection of Zstd (0x28B52FFD)
//  - Dynamic DNA1 struct reflection (32/64-bit, Little/Big Endian)
//  - Dual-Schema Mesh extraction (Blender 4.x CustomData + Blender 2.8-3.6 MVert/MPoly)
//  - Material bNodeTree (ShaderNodeTexImage) & Embedded PackedFile PNG/JPG/TGA/BMP
// ============================================================================

enum class BlendCompressionKind : int {
    Unknown = 0,
    None    = 1,
    Gzip    = 2,
    Zstd    = 3
};

struct BlendFieldDef {
    std::string typeName;
    std::string rawName;
    std::string cleanName;
    size_t      offset    = 0;
    size_t      byteSize  = 0;
    uint32_t    arrayLen  = 1;
    bool        isPointer = false;
};

struct BlendStructDef {
    std::string name;
    uint16_t    sdnaIndex = 0;
    size_t      byteSize  = 0;
    std::vector<BlendFieldDef> fields;
    std::unordered_map<std::string, size_t> fieldMap;
};

struct BlendBlock {
    std::string code;
    uint64_t    oldAddr    = 0;
    uint32_t    sdnaIndex  = 0;
    uint32_t    count      = 0;
    size_t      dataOffset = 0;
    uint32_t    dataSize   = 0;
};

// Reusable SDNA/DNA1 container shared by Fix-122 (Meshes/Materials/Packed Textures) & Fix-123 (Armatures/Skinning/ShapeKeys)
class BlendFile {
public:
    static BlendCompressionKind DetectCompression(const uint8_t* data, size_t size);
    static bool DecompressGzip(const uint8_t* src, size_t srcSize, std::vector<uint8_t>& out);

    bool loadFromFile(const std::string& filepath, std::string* outError = nullptr);
    bool parseFromMemory(std::vector<uint8_t> rawBytes, std::string* outError = nullptr);

    bool     isValid() const { return m_valid; }
    int      getVersion() const { return m_version; }
    size_t   getPointerSize() const { return m_ptrSize; }
    bool     isBigEndian() const { return m_bigEndian; }
    const uint8_t* getRawData() const { return m_data.data(); }
    size_t   getRawSize() const { return m_data.size(); }

    const std::vector<BlendBlock>& getBlocks() const { return m_blocks; }
    const BlendBlock* findBlockByAddr(uint64_t oldAddr) const;
    const BlendStructDef* findStruct(const std::string& name) const;
    const BlendStructDef* getStructByIndex(uint32_t sdnaIdx) const;
    bool hasField(const std::string& structName, const std::string& fieldName) const;

    // Endian-safe low-level scalar readers at absolute byte offset in m_data
    uint16_t readU16At(size_t off) const;
    int16_t  readI16At(size_t off) const;
    uint32_t readU32At(size_t off) const;
    int32_t  readI32At(size_t off) const;
    uint64_t readU64At(size_t off) const;
    float    readF32At(size_t off) const;
    uint64_t readPtrAt(size_t off) const;

    // Reflection-driven struct field readers
    bool        getFieldSpan(const std::string& structName, size_t baseOff, const std::string& fieldName, size_t& outOff, size_t& outSize) const;
    uint64_t    readPtr(const std::string& structName, size_t baseOff, const std::string& fieldName) const;
    int32_t     readI32(const std::string& structName, size_t baseOff, const std::string& fieldName, int32_t fallback = 0) const;
    int16_t     readI16(const std::string& structName, size_t baseOff, const std::string& fieldName, int16_t fallback = 0) const;
    float       readF32(const std::string& structName, size_t baseOff, const std::string& fieldName, float fallback = 0.0f) const;
    bool        readF32Array(const std::string& structName, size_t baseOff, const std::string& fieldName, float* dst, size_t count) const;
    std::string readString(const std::string& structName, size_t baseOff, const std::string& fieldName) const;

private:
    bool parseSDNA(size_t dnaOff, size_t dnaSize, std::string* outError);

    std::vector<uint8_t>                     m_data;
    std::vector<BlendBlock>                  m_blocks;
    std::unordered_map<uint64_t, size_t>     m_addrToBlock;
    std::vector<BlendStructDef>              m_structs;
    std::unordered_map<std::string, size_t>  m_structByName;
    size_t                                   m_ptrSize   = 8;
    bool                                     m_bigEndian = false;
    int                                      m_version   = 0;
    bool                                     m_valid     = false;
};

struct BlendCpuMaterial {
    std::string                name;
    glm::vec4                  baseColor   = glm::vec4(1.0f);
    float                      metallic    = 0.08f;
    float                      roughness   = 0.50f;
    uint8_t                    alphaMode   = 0;
    float                      alphaCutoff = 0.50f;
    bool                       doubleSided = false;
    std::string                albedoName;
    std::string                albedoDiskPath;
    std::vector<unsigned char> albedoPackedBytes;
    std::string                normalName;
    std::string                normalDiskPath;
    std::vector<unsigned char> normalPackedBytes;
};

struct BlendCpuMeshData {
    std::vector<Vertex>              vertices;
    std::vector<uint32_t>            indices;
    std::vector<Model::SubMesh>      subMeshes;
    std::vector<Model::ImportedBone> bones;
    std::vector<Model::MorphTarget>  morphs;
    std::vector<BlendCpuMaterial>    materials;
    ImportNormalizationReport        normReport{};
    int                              blenderVersion     = 0;
    uint32_t                         meshObjectCount    = 0;
    uint32_t                         packedImageCount   = 0;
    uint32_t                         skinnedVertexCount = 0; // [FIX-123] Vertices with valid MDeformVert weights
    uint32_t                         shapeKeyCount      = 0; // [FIX-123] Extracted KeyBlock blendshape count
    float                            parseTimeMs        = 0.0f;
    std::string                      errorMessage;
};

class BlendLoader {
public:
    static bool LoadBlendMeshCPU(
        const std::string& filepath,
        BlendCpuMeshData& outData,
        float importScale = 1.0f,
        bool autoNormalize = true
    );
};

} // namespace Cogent::Resources
