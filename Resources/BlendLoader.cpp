#define NOMINMAX
#include "BlendLoader.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace fs = std::filesystem;

namespace Cogent::Resources {

namespace {

// ============================================================================
// Pure Zero-Dependency RFC 1951 (DEFLATE) + RFC 1952 (GZIP) Inflate Decoder
// Used for Gzip-compressed .blend files (Blender 2.79 / 2.8x / 2.9x)
// ============================================================================
struct BitReader {
    const uint8_t* data = nullptr;
    size_t         size = 0;
    size_t         pos  = 0;
    uint32_t       buf  = 0;
    int            bits = 0;

    bool ensure(int n) {
        while (bits < n) {
            if (pos >= size) return false;
            buf |= static_cast<uint32_t>(data[pos++]) << bits;
            bits += 8;
        }
        return true;
    }

    uint32_t readBits(int n) {
        if (n == 0) return 0u;
        if (!ensure(n)) return 0u;
        const uint32_t v = buf & ((1u << n) - 1u);
        buf >>= n;
        bits -= n;
        return v;
    }

    void alignByte() {
        const int drop = bits & 7;
        buf >>= drop;
        bits -= drop;
    }
};

struct HuffTable {
    static constexpr int MAX_BITS = 15;
    int count[MAX_BITS + 1] = {};
    std::vector<uint16_t> symbols;

    bool build(const uint8_t* lengths, int numSyms) {
        std::memset(count, 0, sizeof(count));
        for (int i = 0; i < numSyms; ++i) {
            if (lengths[i] > MAX_BITS) return false;
            count[lengths[i]]++;
        }
        if (count[0] == numSyms) {
            symbols.clear();
            return true;
        }
        int offsets[MAX_BITS + 1] = {};
        int total = 0;
        for (int b = 1; b <= MAX_BITS; ++b) {
            offsets[b] = total;
            total += count[b];
        }
        symbols.assign(static_cast<size_t>(total), 0u);
        for (int i = 0; i < numSyms; ++i) {
            const uint8_t len = lengths[i];
            if (len > 0) symbols[static_cast<size_t>(offsets[len]++)] = static_cast<uint16_t>(i);
        }
        return true;
    }

    int decode(BitReader& br) const {
        int code = 0, first = 0, idx = 0;
        for (int len = 1; len <= MAX_BITS; ++len) {
            if (!br.ensure(1)) return -1;
            code |= static_cast<int>(br.readBits(1));
            const int c = count[len];
            if (code - c < first) {
                const size_t sIdx = static_cast<size_t>(idx + (code - first));
                return (sIdx < symbols.size()) ? static_cast<int>(symbols[sIdx]) : -1;
            }
            idx += c;
            first = (first + c) << 1;
            code <<= 1;
        }
        return -1;
    }
};

bool InflateRawDeflate(const uint8_t* src, size_t srcSize, std::vector<uint8_t>& out) {
    static constexpr uint16_t kLenBase[29] = {
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258
    };
    static constexpr uint8_t kLenExtra[29] = {
        0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0
    };
    static constexpr uint16_t kDistBase[30] = {
        1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,
        1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
    };
    static constexpr uint8_t kDistExtra[30] = {
        0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13
    };
    static constexpr uint8_t kCodeOrder[19] = {
        16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
    };

    BitReader br{ src, srcSize, 0, 0, 0 };
    bool finalBlock = false;
    while (!finalBlock) {
        if (!br.ensure(3)) return false;
        finalBlock = (br.readBits(1) != 0);
        const uint32_t btype = br.readBits(2);
        if (btype == 0u) {
            br.alignByte();
            if (br.pos + 4 > br.size) return false;
            const uint16_t len  = static_cast<uint16_t>(br.data[br.pos] | (br.data[br.pos + 1] << 8));
            const uint16_t nlen = static_cast<uint16_t>(br.data[br.pos + 2] | (br.data[br.pos + 3] << 8));
            br.pos += 4;
            if ((len ^ 0xFFFFu) != nlen || br.pos + len > br.size) return false;
            out.insert(out.end(), br.data + br.pos, br.data + br.pos + len);
            br.pos += len;
        } else if (btype == 1u || btype == 2u) {
            HuffTable litLenTbl{}, distTbl{};
            if (btype == 1u) {
                uint8_t ll[288];
                for (int i = 0; i <= 143; ++i) ll[i] = 8;
                for (int i = 144; i <= 255; ++i) ll[i] = 9;
                for (int i = 256; i <= 279; ++i) ll[i] = 7;
                for (int i = 280; i <= 287; ++i) ll[i] = 8;
                uint8_t dl[32];
                std::memset(dl, 5, sizeof(dl));
                litLenTbl.build(ll, 288);
                distTbl.build(dl, 32);
            } else {
                const int hlit  = static_cast<int>(br.readBits(5)) + 257;
                const int hdist = static_cast<int>(br.readBits(5)) + 1;
                const int hclen = static_cast<int>(br.readBits(4)) + 4;
                if (hlit > 286 || hdist > 30) return false;
                uint8_t cl[19] = {};
                for (int i = 0; i < hclen; ++i) cl[kCodeOrder[i]] = static_cast<uint8_t>(br.readBits(3));
                HuffTable clTbl{};
                if (!clTbl.build(cl, 19)) return false;

                std::vector<uint8_t> lengths(static_cast<size_t>(hlit + hdist), 0u);
                int idx = 0;
                while (idx < hlit + hdist) {
                    const int sym = clTbl.decode(br);
                    if (sym < 0) return false;
                    if (sym < 16) {
                        lengths[static_cast<size_t>(idx++)] = static_cast<uint8_t>(sym);
                    } else if (sym == 16) {
                        if (idx == 0) return false;
                        const int rep = static_cast<int>(br.readBits(2)) + 3;
                        const uint8_t prev = lengths[static_cast<size_t>(idx - 1)];
                        for (int r = 0; r < rep && idx < hlit + hdist; ++r) lengths[static_cast<size_t>(idx++)] = prev;
                    } else if (sym == 17) {
                        const int rep = static_cast<int>(br.readBits(3)) + 3;
                        for (int r = 0; r < rep && idx < hlit + hdist; ++r) lengths[static_cast<size_t>(idx++)] = 0u;
                    } else if (sym == 18) {
                        const int rep = static_cast<int>(br.readBits(7)) + 11;
                        for (int r = 0; r < rep && idx < hlit + hdist; ++r) lengths[static_cast<size_t>(idx++)] = 0u;
                    } else {
                        return false;
                    }
                }
                if (!litLenTbl.build(lengths.data(), hlit)) return false;
                if (!distTbl.build(lengths.data() + hlit, hdist)) return false;
            }

            while (true) {
                const int sym = litLenTbl.decode(br);
                if (sym < 0) return false;
                if (sym < 256) {
                    out.push_back(static_cast<uint8_t>(sym));
                } else if (sym == 256) {
                    break;
                } else {
                    const int lIdx = sym - 257;
                    if (lIdx < 0 || lIdx >= 29) return false;
                    const uint32_t length = kLenBase[lIdx] + br.readBits(kLenExtra[lIdx]);
                    const int dIdx = distTbl.decode(br);
                    if (dIdx < 0 || dIdx >= 30) return false;
                    const uint32_t dist = kDistBase[dIdx] + br.readBits(kDistExtra[dIdx]);
                    if (dist == 0 || dist > out.size()) return false;
                    out.reserve(out.size() + length);
                    for (uint32_t k = 0; k < length; ++k) {
                        out.push_back(out[out.size() - dist]);
                    }
                }
            }
        } else {
            return false;
        }
    }
    return true;
}

std::string ToLowerStr(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string CleanFieldName(const std::string& raw, bool& outIsPtr, uint32_t& outArrayLen) {
    outIsPtr = false;
    outArrayLen = 1;
    std::string s = raw;
    if (!s.empty() && s[0] == '*') outIsPtr = true;
    if (s.find('(') != std::string::npos) outIsPtr = true;

    size_t pos = 0;
    while ((pos = s.find('[', pos)) != std::string::npos) {
        const size_t end = s.find(']', pos + 1);
        if (end == std::string::npos) break;
        const std::string numStr = s.substr(pos + 1, end - pos - 1);
        try {
            const int dim = std::stoi(numStr);
            if (dim > 0) outArrayLen *= static_cast<uint32_t>(dim);
        } catch (...) {}
        pos = end + 1;
    }

    size_t start = 0;
    while (start < s.size() && s[start] == '*') ++start;
    std::string clean = s.substr(start);
    const size_t parenOpen = clean.find('(');
    if (parenOpen != std::string::npos) {
        const size_t parenClose = clean.find(')', parenOpen + 1);
        if (parenClose != std::string::npos) {
            clean = clean.substr(parenOpen + 1, parenClose - parenOpen - 1);
            size_t p2 = 0;
            while (p2 < clean.size() && clean[p2] == '*') ++p2;
            clean = clean.substr(p2);
        }
    }
    const size_t brk = clean.find('[');
    if (brk != std::string::npos) clean = clean.substr(0, brk);
    return clean;
}

std::string StripBlendIdPrefix(const std::string& idName) {
    if (idName.size() >= 2 &&
        std::isupper(static_cast<unsigned char>(idName[0])) &&
        std::isupper(static_cast<unsigned char>(idName[1]))) {
        return idName.substr(2);
    }
    return idName;
}

std::string ResolveBlendDiskTexture(const fs::path& blendDir, const std::string& rawPath) {
    if (rawPath.empty()) return "";
    std::string pStr = rawPath;
    const bool blendRel = (pStr.rfind("//", 0) == 0);
    if (blendRel) pStr = pStr.substr(2);
    std::replace(pStr.begin(), pStr.end(), '\\', '/');

    std::error_code ec;
    fs::path p(pStr);
    if (!blendRel && fs::exists(p, ec) && fs::is_regular_file(p, ec)) return p.string();
    if (!blendDir.empty() && fs::exists(blendDir / p, ec) && fs::is_regular_file(blendDir / p, ec)) {
        return (blendDir / p).string();
    }
    // Fallback: filename right next to .blend or in sibling Textures/ folder
    const fs::path fn = p.filename();
    if (!fn.empty() && !blendDir.empty()) {
        if (fs::exists(blendDir / fn, ec) && fs::is_regular_file(blendDir / fn, ec)) return (blendDir / fn).string();
        for (const char* sub : { "Textures", "textures", "tex", "Tex" }) {
            if (fs::exists(blendDir / sub / fn, ec) && fs::is_regular_file(blendDir / sub / fn, ec)) {
                return (blendDir / sub / fn).string();
            }
        }
    }
    return "";
}

void ClassifyBlendMaterialMode(const std::string& matName, const std::string& texName, bool isMultiMat, uint8_t& outAlphaMode, bool& outDoubleSided) {
    const std::string s = ToLowerStr(matName + " " + texName);
    auto hasAny = [&](std::initializer_list<const char*> keys) {
        for (const char* k : keys) if (s.find(k) != std::string::npos) return true;
        return false;
    };
    const bool isFaceOrEye = hasAny({ "face", "skin", "head", "eye", "iris", "pupil", "mouth", "teeth", "brow" });
    const bool isCutout    = hasAny({ "alpha", "eyelash", "lash", "lace", "veil", "foliage", "leaf", "leaves", "feather", "cutout" });
    outAlphaMode   = (!isFaceOrEye && isCutout) ? 1 : 0;
    outDoubleSided = isMultiMat || hasAny({ "hair", "bang", "cloth", "skirt", "dress", "cape", "ribbon", "alpha", "veil", "up", "down" });
}

} // anonymous namespace

// ============================================================================
// BlendFile — Container, Gzip Inflate & Dynamic DNA1 Reflection Engine
// ============================================================================
BlendCompressionKind BlendFile::DetectCompression(const uint8_t* data, size_t size) {
    if (!data || size < 4) return BlendCompressionKind::Unknown;
    if (size >= 7 && std::memcmp(data, "BLENDER", 7) == 0) return BlendCompressionKind::None;
    if (data[0] == 0x1Fu && data[1] == 0x8Bu) return BlendCompressionKind::Gzip;
    if (data[0] == 0x28u && data[1] == 0xB5u && data[2] == 0x2Fu && data[3] == 0xFDu) return BlendCompressionKind::Zstd;
    return BlendCompressionKind::Unknown;
}

bool BlendFile::DecompressGzip(const uint8_t* src, size_t srcSize, std::vector<uint8_t>& out) {
    out.clear();
    if (!src || srcSize < 18 || src[0] != 0x1Fu || src[1] != 0x8Bu || src[2] != 8u) return false;
    const uint8_t flg = src[3];
    size_t pos = 10;
    if (flg & 0x04u) { // FEXTRA
        if (pos + 2 > srcSize) return false;
        const uint16_t xlen = static_cast<uint16_t>(src[pos] | (src[pos + 1] << 8));
        pos += 2 + xlen;
    }
    if (flg & 0x08u) { // FNAME
        while (pos < srcSize && src[pos] != 0) ++pos;
        ++pos;
    }
    if (flg & 0x10u) { // FCOMMENT
        while (pos < srcSize && src[pos] != 0) ++pos;
        ++pos;
    }
    if (flg & 0x02u) pos += 2; // FHCRC
    if (pos + 8 > srcSize) return false;

    const size_t deflateLen = srcSize - pos - 8;
    return InflateRawDeflate(src + pos, deflateLen, out);
}

bool BlendFile::loadFromFile(const std::string& filepath, std::string* outError) {
    std::ifstream in(filepath, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        if (outError) *outError = "Failed to open .blend file: " + filepath;
        return false;
    }
    const std::streamsize fsize = in.tellg();
    if (fsize < 12) {
        if (outError) *outError = "File too small to be a valid .blend: " + filepath;
        return false;
    }
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> raw(static_cast<size_t>(fsize));
    if (!in.read(reinterpret_cast<char*>(raw.data()), fsize)) {
        if (outError) *outError = "Failed reading .blend bytes: " + filepath;
        return false;
    }
    return parseFromMemory(std::move(raw), outError);
}

bool BlendFile::parseFromMemory(std::vector<uint8_t> rawBytes, std::string* outError) {
    m_valid = false;
    m_blocks.clear();
    m_addrToBlock.clear();
    m_structs.clear();
    m_structByName.clear();
    m_data.clear();

    const BlendCompressionKind comp = DetectCompression(rawBytes.data(), rawBytes.size());
    if (comp == BlendCompressionKind::Gzip) {
        std::vector<uint8_t> inflated;
        if (!DecompressGzip(rawBytes.data(), rawBytes.size(), inflated)) {
            if (outError) *outError = "Failed to decompress Gzip-compressed .blend stream";
            return false;
        }
        m_data = std::move(inflated);
    } else if (comp == BlendCompressionKind::Zstd) {
        if (outError) *outError = "Zstd-compressed .blend (0x28B52FFD) detected: re-save in Blender with 'Compress' unchecked or run 'zstd -d'";
        return false;
    } else if (comp == BlendCompressionKind::None) {
        m_data = std::move(rawBytes);
    } else {
        if (outError) *outError = "Invalid .blend signature (expected BLENDER header)";
        return false;
    }

    if (m_data.size() < 12 || std::memcmp(m_data.data(), "BLENDER", 7) != 0) {
        if (outError) *outError = "Decompressed stream does not begin with BLENDER header";
        return false;
    }

    // Parse standard 12-byte header ("BLENDER-v402" / "BLENDER_v280") or Blender 5.0 17-byte header
    size_t off = 12;
    bool blender5LargeHeader = false;
    if (m_data[7] == '-' || m_data[7] == '_') {
        m_ptrSize   = (m_data[7] == '-') ? 8 : 4;
        m_bigEndian = (m_data[8] == 'V');
        char verBuf[4] = { static_cast<char>(m_data[9]), static_cast<char>(m_data[10]), static_cast<char>(m_data[11]), '\0' };
        try { m_version = std::stoi(verBuf); } catch (...) { m_version = 0; }
        off = 12;
    } else if (m_data.size() >= 17 && std::isdigit(m_data[7])) {
        // Blender 5.0+ extended header: "BLENDER17-01v0500"
        m_ptrSize   = 8;
        m_bigEndian = (m_data[12] == 'V');
        char verBuf[5] = { static_cast<char>(m_data[13]), static_cast<char>(m_data[14]), static_cast<char>(m_data[15]), static_cast<char>(m_data[16]), '\0' };
        try { m_version = std::stoi(verBuf); } catch (...) { m_version = 500; }
        off = 17;
        blender5LargeHeader = true;
    } else {
        if (outError) *outError = "Unrecognized BLENDER header layout";
        return false;
    }

    const size_t bheadSize = blender5LargeHeader ? 32 : (m_ptrSize == 8 ? 24 : 20);
    size_t dnaOff = 0, dnaSize = 0;

    while (off + bheadSize <= m_data.size()) {
        BlendBlock blk{};
        char c4[5] = {
            static_cast<char>(m_data[off + 0]),
            static_cast<char>(m_data[off + 1]),
            static_cast<char>(m_data[off + 2]),
            static_cast<char>(m_data[off + 3]),
            '\0'
        };
        size_t codeLen = 4;
        while (codeLen > 0 && c4[codeLen - 1] == '\0') --codeLen;
        blk.code.assign(c4, codeLen);

        if (blender5LargeHeader) {
            blk.sdnaIndex = readU32At(off + 4);
            blk.oldAddr   = readU64At(off + 8);
            blk.dataSize  = static_cast<uint32_t>(readU64At(off + 16));
            blk.count     = static_cast<uint32_t>(readU64At(off + 24));
        } else if (m_ptrSize == 8) {
            blk.dataSize  = readU32At(off + 4);
            blk.oldAddr   = readU64At(off + 8);
            blk.sdnaIndex = readU32At(off + 16);
            blk.count     = readU32At(off + 20);
        } else {
            blk.dataSize  = readU32At(off + 4);
            blk.oldAddr   = readU32At(off + 8);
            blk.sdnaIndex = readU32At(off + 12);
            blk.count     = readU32At(off + 16);
        }

        off += bheadSize;
        blk.dataOffset = off;
        if (off + blk.dataSize > m_data.size()) break;

        const size_t bIdx = m_blocks.size();
        m_blocks.push_back(blk);
        if (blk.oldAddr != 0) m_addrToBlock[blk.oldAddr] = bIdx;

        if (blk.code == "DNA1") {
            dnaOff  = blk.dataOffset;
            dnaSize = blk.dataSize;
        }
        if (blk.code == "ENDB") break;
        off += blk.dataSize;
    }

    if (dnaSize < 16) {
        if (outError) *outError = "Missing DNA1 (SDNA) reflection block in .blend file";
        return false;
    }
    if (!parseSDNA(dnaOff, dnaSize, outError)) return false;

    m_valid = true;
    return true;
}

bool BlendFile::parseSDNA(size_t dnaOff, size_t dnaSize, std::string* outError) {
    const size_t dnaEnd = dnaOff + dnaSize;
    if (dnaEnd > m_data.size() || std::memcmp(m_data.data() + dnaOff, "SDNA", 4) != 0) {
        if (outError) *outError = "Invalid SDNA magic inside DNA1 block";
        return false;
    }

    size_t pos = dnaOff + 4;
    auto align4 = [&]() {
        const size_t rel = pos - dnaOff;
        pos = dnaOff + ((rel + 3u) & ~size_t(3u));
    };
    auto expectTag = [&](const char* tag) -> bool {
        if (pos + 4 > dnaEnd || std::memcmp(m_data.data() + pos, tag, 4) != 0) return false;
        pos += 4;
        return true;
    };

    // 1. NAME
    if (!expectTag("NAME") || pos + 4 > dnaEnd) { if (outError) *outError = "SDNA missing NAME"; return false; }
    const uint32_t nNames = readU32At(pos); pos += 4;
    std::vector<std::string> names;
    names.reserve(nNames);
    for (uint32_t i = 0; i < nNames; ++i) {
        const size_t s = pos;
        while (pos < dnaEnd && m_data[pos] != 0) ++pos;
        if (pos >= dnaEnd) return false;
        names.emplace_back(reinterpret_cast<const char*>(m_data.data() + s), pos - s);
        ++pos;
    }
    align4();

    // 2. TYPE
    if (!expectTag("TYPE") || pos + 4 > dnaEnd) { if (outError) *outError = "SDNA missing TYPE"; return false; }
    const uint32_t nTypes = readU32At(pos); pos += 4;
    std::vector<std::string> types;
    types.reserve(nTypes);
    for (uint32_t i = 0; i < nTypes; ++i) {
        const size_t s = pos;
        while (pos < dnaEnd && m_data[pos] != 0) ++pos;
        if (pos >= dnaEnd) return false;
        types.emplace_back(reinterpret_cast<const char*>(m_data.data() + s), pos - s);
        ++pos;
    }
    align4();

    // 3. TLEN
    if (!expectTag("TLEN") || pos + nTypes * 2 > dnaEnd) { if (outError) *outError = "SDNA missing TLEN"; return false; }
    std::vector<uint16_t> tlens(nTypes, 0u);
    for (uint32_t i = 0; i < nTypes; ++i) {
        tlens[i] = readU16At(pos);
        pos += 2;
    }
    align4();

    // 4. STRC
    if (!expectTag("STRC") || pos + 4 > dnaEnd) { if (outError) *outError = "SDNA missing STRC"; return false; }
    const uint32_t nStructs = readU32At(pos); pos += 4;
    m_structs.reserve(nStructs);

    for (uint32_t si = 0; si < nStructs; ++si) {
        if (pos + 4 > dnaEnd) return false;
        const uint16_t typeIdx   = readU16At(pos); pos += 2;
        const uint16_t numFields = readU16At(pos); pos += 2;
        if (typeIdx >= nTypes) return false;

        BlendStructDef sd{};
        sd.name      = types[typeIdx];
        sd.sdnaIndex = static_cast<uint16_t>(si);
        sd.byteSize  = tlens[typeIdx];
        sd.fields.reserve(numFields);

        size_t curOff = 0;
        for (uint16_t fi = 0; fi < numFields; ++fi) {
            if (pos + 4 > dnaEnd) return false;
            const uint16_t fType = readU16At(pos); pos += 2;
            const uint16_t fName = readU16At(pos); pos += 2;
            if (fType >= nTypes || fName >= nNames) return false;

            BlendFieldDef fd{};
            fd.typeName  = types[fType];
            fd.rawName   = names[fName];
            fd.cleanName = CleanFieldName(fd.rawName, fd.isPointer, fd.arrayLen);
            fd.offset    = curOff;
            const size_t elemSz = fd.isPointer ? m_ptrSize : static_cast<size_t>(tlens[fType]);
            fd.byteSize  = elemSz * static_cast<size_t>(fd.arrayLen);
            curOff      += fd.byteSize;

            sd.fieldMap[fd.cleanName] = sd.fields.size();
            sd.fields.push_back(std::move(fd));
        }

        m_structByName[sd.name] = m_structs.size();
        m_structs.push_back(std::move(sd));
    }
    return true;
}

const BlendBlock* BlendFile::findBlockByAddr(uint64_t oldAddr) const {
    if (oldAddr == 0) return nullptr;
    auto it = m_addrToBlock.find(oldAddr);
    return (it != m_addrToBlock.end()) ? &m_blocks[it->second] : nullptr;
}

const BlendStructDef* BlendFile::findStruct(const std::string& name) const {
    auto it = m_structByName.find(name);
    return (it != m_structByName.end()) ? &m_structs[it->second] : nullptr;
}

const BlendStructDef* BlendFile::getStructByIndex(uint32_t sdnaIdx) const {
    return (sdnaIdx < m_structs.size()) ? &m_structs[sdnaIdx] : nullptr;
}

bool BlendFile::hasField(const std::string& structName, const std::string& fieldName) const {
    const auto* st = findStruct(structName);
    return st && (st->fieldMap.find(fieldName) != st->fieldMap.end());
}

uint16_t BlendFile::readU16At(size_t off) const {
    if (off + 2 > m_data.size()) return 0u;
    if (!m_bigEndian) return static_cast<uint16_t>(m_data[off] | (m_data[off + 1] << 8));
    return static_cast<uint16_t>((m_data[off] << 8) | m_data[off + 1]);
}

int16_t BlendFile::readI16At(size_t off) const {
    return static_cast<int16_t>(readU16At(off));
}

uint32_t BlendFile::readU32At(size_t off) const {
    if (off + 4 > m_data.size()) return 0u;
    if (!m_bigEndian) {
        return static_cast<uint32_t>(m_data[off]) |
               (static_cast<uint32_t>(m_data[off + 1]) << 8) |
               (static_cast<uint32_t>(m_data[off + 2]) << 16) |
               (static_cast<uint32_t>(m_data[off + 3]) << 24);
    }
    return (static_cast<uint32_t>(m_data[off]) << 24) |
           (static_cast<uint32_t>(m_data[off + 1]) << 16) |
           (static_cast<uint32_t>(m_data[off + 2]) << 8) |
           static_cast<uint32_t>(m_data[off + 3]);
}

int32_t BlendFile::readI32At(size_t off) const {
    return static_cast<int32_t>(readU32At(off));
}

uint64_t BlendFile::readU64At(size_t off) const {
    if (off + 8 > m_data.size()) return 0ULL;
    if (!m_bigEndian) {
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) v |= static_cast<uint64_t>(m_data[off + i]) << (8 * i);
        return v;
    }
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = (v << 8) | static_cast<uint64_t>(m_data[off + i]);
    return v;
}

float BlendFile::readF32At(size_t off) const {
    const uint32_t bits = readU32At(off);
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(float));
    return f;
}

uint64_t BlendFile::readPtrAt(size_t off) const {
    return (m_ptrSize == 8) ? readU64At(off) : static_cast<uint64_t>(readU32At(off));
}

bool BlendFile::getFieldSpan(const std::string& structName, size_t baseOff, const std::string& fieldName, size_t& outOff, size_t& outSize) const {
    const auto* st = findStruct(structName);
    if (!st) return false;
    auto it = st->fieldMap.find(fieldName);
    if (it == st->fieldMap.end()) return false;
    const auto& fd = st->fields[it->second];
    if (baseOff + fd.offset + fd.byteSize > m_data.size()) return false;
    outOff  = baseOff + fd.offset;
    outSize = fd.byteSize;
    return true;
}

uint64_t BlendFile::readPtr(const std::string& structName, size_t baseOff, const std::string& fieldName) const {
    size_t off = 0, sz = 0;
    if (!getFieldSpan(structName, baseOff, fieldName, off, sz)) return 0ULL;
    return readPtrAt(off);
}

int32_t BlendFile::readI32(const std::string& structName, size_t baseOff, const std::string& fieldName, int32_t fallback) const {
    size_t off = 0, sz = 0;
    if (!getFieldSpan(structName, baseOff, fieldName, off, sz)) return fallback;
    if (sz == 4) return readI32At(off);
    if (sz == 2) return static_cast<int32_t>(readI16At(off));
    if (sz == 1) return static_cast<int32_t>(static_cast<int8_t>(m_data[off]));
    return fallback;
}

int16_t BlendFile::readI16(const std::string& structName, size_t baseOff, const std::string& fieldName, int16_t fallback) const {
    size_t off = 0, sz = 0;
    if (!getFieldSpan(structName, baseOff, fieldName, off, sz)) return fallback;
    if (sz == 2) return readI16At(off);
    if (sz == 4) return static_cast<int16_t>(readI32At(off));
    return fallback;
}

float BlendFile::readF32(const std::string& structName, size_t baseOff, const std::string& fieldName, float fallback) const {
    size_t off = 0, sz = 0;
    if (!getFieldSpan(structName, baseOff, fieldName, off, sz) || sz < 4) return fallback;
    return readF32At(off);
}

bool BlendFile::readF32Array(const std::string& structName, size_t baseOff, const std::string& fieldName, float* dst, size_t count) const {
    size_t off = 0, sz = 0;
    if (!getFieldSpan(structName, baseOff, fieldName, off, sz) || sz < count * 4) return false;
    for (size_t i = 0; i < count; ++i) dst[i] = readF32At(off + i * 4);
    return true;
}

std::string BlendFile::readString(const std::string& structName, size_t baseOff, const std::string& fieldName) const {
    size_t off = 0, sz = 0;
    if (!getFieldSpan(structName, baseOff, fieldName, off, sz)) return "";
    size_t len = 0;
    while (len < sz && m_data[off + len] != 0) ++len;
    return std::string(reinterpret_cast<const char*>(m_data.data() + off), len);
}

// ============================================================================
// BlendLoader — Dual-Schema Mesh + NodeTree Material + PackedFile Extraction
// ============================================================================
bool BlendLoader::LoadBlendMeshCPU(
    const std::string& filepath,
    BlendCpuMeshData& outData,
    float importScale,
    bool autoNormalize)
{
    auto t0 = std::chrono::high_resolution_clock::now();
    outData = BlendCpuMeshData{};

    BlendFile bf;
    std::string err;
    if (!bf.loadFromFile(filepath, &err)) {
        outData.errorMessage = err;
        return false;
    }
    outData.blenderVersion = bf.getVersion();
    const fs::path blendDir = fs::path(filepath).parent_path();
    const std::string assetName = fs::path(filepath).stem().string();

    // Helper: extract PackedFile bytes or disk path from an Image (IM) block
    auto extractImageBlock = [&](const BlendBlock* imBlk, std::string& outName, std::string& outDiskPath, std::vector<unsigned char>& outPacked) -> bool {
        if (!imBlk) return false;
        outName = StripBlendIdPrefix(bf.readString("ID", imBlk->dataOffset, "name"));
        const std::string rawPath = bf.readString("Image", imBlk->dataOffset, "name");

        // 1. Direct Image::packedfile
        uint64_t pfPtr = bf.readPtr("Image", imBlk->dataOffset, "packedfile");
        // 2. Fallback: Image::packedfiles ListBase -> ImagePackedFile::packedfile
        if (pfPtr == 0) {
            size_t lbOff = 0, lbSz = 0;
            if (bf.getFieldSpan("Image", imBlk->dataOffset, "packedfiles", lbOff, lbSz) && lbSz >= bf.getPointerSize()) {
                const uint64_t ipfPtr = bf.readPtrAt(lbOff);
                if (const auto* ipfBlk = bf.findBlockByAddr(ipfPtr)) {
                    pfPtr = bf.readPtr("ImagePackedFile", ipfBlk->dataOffset, "packedfile");
                }
            }
        }
        if (const auto* pfBlk = bf.findBlockByAddr(pfPtr)) {
            const int32_t pSize   = bf.readI32("PackedFile", pfBlk->dataOffset, "size", 0);
            const uint64_t pData  = bf.readPtr("PackedFile", pfBlk->dataOffset, "data");
            const auto* dataBlk   = bf.findBlockByAddr(pData);
            if (dataBlk && pSize > 0 && static_cast<size_t>(pSize) <= dataBlk->dataSize) {
                const uint8_t* ptr = bf.getRawData() + dataBlk->dataOffset;
                outPacked.assign(ptr, ptr + static_cast<size_t>(pSize));
                outData.packedImageCount++;
                return true;
            }
        }

        // 3. External file fallback
        outDiskPath = ResolveBlendDiskTexture(blendDir, rawPath);
        return !outDiskPath.empty();
    };

    // Helper: inspect Material (MA) block -> bNodeTree -> ShaderNodeTexImage -> Albedo + Normal Map
    auto parseMaterialBlock = [&](const BlendBlock* maBlk, size_t fallbackIdx, bool isMultiMat) -> BlendCpuMaterial {
        BlendCpuMaterial cm{};
        if (!maBlk) {
            cm.name = assetName + "_Mat" + std::to_string(fallbackIdx);
            cm.doubleSided = isMultiMat;
            return cm;
        }
        cm.name = StripBlendIdPrefix(bf.readString("ID", maBlk->dataOffset, "name"));
        if (cm.name.empty()) cm.name = assetName + "_Mat" + std::to_string(fallbackIdx);

        const float mr = bf.readF32("Material", maBlk->dataOffset, "r", 1.0f);
        const float mg = bf.readF32("Material", maBlk->dataOffset, "g", 1.0f);
        const float mb = bf.readF32("Material", maBlk->dataOffset, "b", 1.0f);
        const float ma = bf.readF32("Material", maBlk->dataOffset, "a", 1.0f);
        cm.baseColor = glm::vec4(std::clamp(mr, 0.0f, 1.0f), std::clamp(mg, 0.0f, 1.0f), std::clamp(mb, 0.0f, 1.0f), std::clamp(ma, 0.05f, 1.0f));
        cm.metallic  = std::clamp(bf.readF32("Material", maBlk->dataOffset, "metallic", 0.08f), 0.0f, 1.0f);
        cm.roughness = std::clamp(bf.readF32("Material", maBlk->dataOffset, "roughness", 0.50f), 0.12f, 1.0f);

        const uint64_t ntPtr = bf.readPtr("Material", maBlk->dataOffset, "nodetree");
        if (const auto* ntBlk = bf.findBlockByAddr(ntPtr)) {
            size_t nodesOff = 0, nodesSz = 0;
            if (bf.getFieldSpan("bNodeTree", ntBlk->dataOffset, "nodes", nodesOff, nodesSz) && nodesSz >= bf.getPointerSize()) {
                // Collect all ShaderNodeTexImage nodes & score them for Albedo vs Normal Map!
                int bestAlbedoScore = -9999;
                const BlendBlock* bestAlbedoIm = nullptr;
                int bestNormalScore = -9999;
                const BlendBlock* bestNormalIm = nullptr;

                // Optional: also check bNodeLinks into Principled BSDF "Base Color" / "Normal"
                std::unordered_map<uint64_t, std::string> nodeToTargetSocket;
                size_t linksOff = 0, linksSz = 0;
                if (bf.getFieldSpan("bNodeTree", ntBlk->dataOffset, "links", linksOff, linksSz) && linksSz >= bf.getPointerSize()) {
                    uint64_t lkPtr = bf.readPtrAt(linksOff);
                    int guard = 0;
                    while (const auto* lkBlk = bf.findBlockByAddr(lkPtr)) {
                        if (++guard > 4096) break;
                        const uint64_t fromNode = bf.readPtr("bNodeLink", lkBlk->dataOffset, "fromnode");
                        const uint64_t toSock   = bf.readPtr("bNodeLink", lkBlk->dataOffset, "tosock");
                        if (fromNode != 0 && toSock != 0) {
                            if (const auto* skBlk = bf.findBlockByAddr(toSock)) {
                                const std::string sName = ToLowerStr(bf.readString("bNodeSocket", skBlk->dataOffset, "name"));
                                if (!sName.empty()) nodeToTargetSocket[fromNode] = sName;
                            }
                        }
                        lkPtr = bf.readPtr("bNodeLink", lkBlk->dataOffset, "next");
                    }
                }

                uint64_t nPtr = bf.readPtrAt(nodesOff);
                int guard = 0;
                while (const auto* nBlk = bf.findBlockByAddr(nPtr)) {
                    if (++guard > 4096) break;
                    const std::string idname = bf.readString("bNode", nBlk->dataOffset, "idname");
                    if (idname == "ShaderNodeTexImage") {
                        const uint64_t imPtr = bf.readPtr("bNode", nBlk->dataOffset, "id");
                        if (const auto* imBlk = bf.findBlockByAddr(imPtr)) {
                            const std::string imName = StripBlendIdPrefix(bf.readString("ID", imBlk->dataOffset, "name"));
                            const std::string nLabel = bf.readString("bNode", nBlk->dataOffset, "label");
                            const std::string nName  = bf.readString("bNode", nBlk->dataOffset, "name");
                            const std::string comb   = ToLowerStr(imName + " " + nLabel + " " + nName);
                            const auto sockIt        = nodeToTargetSocket.find(nBlk->oldAddr);
                            const std::string toSock = (sockIt != nodeToTargetSocket.end()) ? sockIt->second : "";

                            // Score Albedo candidate
                            int aScore = 0;
                            if (toSock.find("base color") != std::string::npos || toSock == "color" || toSock.find("diffuse") != std::string::npos) aScore += 100;
                            if (comb.find("_d.") != std::string::npos || comb.find("_d ") != std::string::npos ||
                                comb.find("diffuse") != std::string::npos || comb.find("albedo") != std::string::npos ||
                                comb.find("basecolor") != std::string::npos || comb.find("base_color") != std::string::npos ||
                                comb.find("(srgb)") != std::string::npos || comb.find("texture_d") != std::string::npos ||
                                comb.find("_color") != std::string::npos) aScore += 50;
                            if (comb.find("_n.") != std::string::npos || comb.find("_n ") != std::string::npos ||
                                comb.find("normal") != std::string::npos || comb.find("texture_n") != std::string::npos ||
                                comb.find("_id.") != std::string::npos || comb.find("texture_id") != std::string::npos ||
                                comb.find("_hm.") != std::string::npos || comb.find("_hm ") != std::string::npos ||
                                comb.find("_sdf") != std::string::npos || comb.find("non-color") != std::string::npos ||
                                comb.find("_ramp") != std::string::npos || comb.find("_mask") != std::string::npos ||
                                comb.find("_ao.") != std::string::npos || comb.find("_rough") != std::string::npos ||
                                comb.find("_metal") != std::string::npos || comb.find("lightmap") != std::string::npos) aScore -= 120;

                            if (aScore > bestAlbedoScore) {
                                bestAlbedoScore = aScore;
                                bestAlbedoIm    = imBlk;
                            }

                            // Score Normal Map candidate
                            int nScore = -10;
                            if (toSock.find("normal") != std::string::npos || toSock.find("bump") != std::string::npos) nScore += 100;
                            if (comb.find("_n.") != std::string::npos || comb.find("_n ") != std::string::npos ||
                                comb.find("texture_n") != std::string::npos || comb.find("normal") != std::string::npos ||
                                comb.find("_nrm") != std::string::npos || comb.find("_nor.") != std::string::npos) nScore += 60;
                            if (comb.find("_d.") != std::string::npos || comb.find("_id.") != std::string::npos ||
                                comb.find("_hm.") != std::string::npos) nScore -= 100;

                            if (nScore > 20 && nScore > bestNormalScore) {
                                bestNormalScore = nScore;
                                bestNormalIm    = imBlk;
                            }
                        }
                    }
                    nPtr = bf.readPtr("bNode", nBlk->dataOffset, "next");
                }

                if (bestAlbedoIm && bestAlbedoScore > -50) {
                    if (extractImageBlock(bestAlbedoIm, cm.albedoName, cm.albedoDiskPath, cm.albedoPackedBytes)) {
                        // Textured Blender shader nodes keep white albedo tint so texture colors stay crisp!
                        cm.baseColor = glm::vec4(1.0f);
                    }
                }
                if (bestNormalIm) {
                    extractImageBlock(bestNormalIm, cm.normalName, cm.normalDiskPath, cm.normalPackedBytes);
                }
            }
        }

        ClassifyBlendMaterialMode(cm.name, cm.albedoName, isMultiMat, cm.alphaMode, cm.doubleSided);
        return cm;
    };

    // Helper: locate a CustomDataLayer inside a Mesh's vdata / pdata / ldata
    auto findCustomDataLayer = [&](size_t meshOff, const char* cdField, const char* preferredName, int preferredType) -> const BlendBlock* {
        size_t cdOff = 0, cdSz = 0;
        if (!bf.getFieldSpan("Mesh", meshOff, cdField, cdOff, cdSz)) return nullptr;
        const int32_t totlayer = bf.readI32("CustomData", cdOff, "totlayer", 0);
        const uint64_t layersPtr = bf.readPtr("CustomData", cdOff, "layers");
        const auto* layersBlk = bf.findBlockByAddr(layersPtr);
        const auto* cdlStruct = bf.findStruct("CustomDataLayer");
        if (!layersBlk || !cdlStruct || totlayer <= 0) return nullptr;

        const size_t stride = cdlStruct->byteSize;
        const int maxL = std::min<int>(totlayer, static_cast<int>(layersBlk->count));
        const BlendBlock* typeFallback = nullptr;
        for (int li = 0; li < maxL; ++li) {
            const size_t lPos = layersBlk->dataOffset + static_cast<size_t>(li) * stride;
            const int32_t lType = bf.readI32("CustomDataLayer", lPos, "type", -1);
            const std::string lName = bf.readString("CustomDataLayer", lPos, "name");
            const uint64_t dataPtr = bf.readPtr("CustomDataLayer", lPos, "data");
            const auto* dataBlk = bf.findBlockByAddr(dataPtr);
            if (!dataBlk) continue;
            if (preferredName && preferredName[0] && lName == preferredName) return dataBlk;
            if (preferredType >= 0 && lType == preferredType && !typeFallback) typeFallback = dataBlk;
        }
        return typeFallback;
    };

    // Helper: compute Blender Object world transform (supports Blender 2.8-4.1 obmat AND Blender 4.2+ loc/rot/size)
    auto computeObjectWorldMatrix = [&](const BlendBlock* obBlk) -> glm::mat4 {
        if (!obBlk) return glm::mat4(1.0f);
        float m16[16] = {};
        if (bf.readF32Array("Object", obBlk->dataOffset, "obmat", m16, 16)) {
            const glm::mat4 cand = glm::make_mat4(m16);
            if (std::abs(glm::determinant(glm::mat3(cand))) > 1e-8f) return cand;
        }
        auto localFromOb = [&](const BlendBlock* ob) -> glm::mat4 {
            float loc[3] = { 0, 0, 0 }, rot[3] = { 0, 0, 0 }, sz[3] = { 1, 1, 1 };
            bf.readF32Array("Object", ob->dataOffset, "loc", loc, 3);
            bf.readF32Array("Object", ob->dataOffset, "rot", rot, 3);
            if (!bf.readF32Array("Object", ob->dataOffset, "size", sz, 3)) { sz[0] = sz[1] = sz[2] = 1.0f; }
            glm::mat4 m = glm::translate(glm::mat4(1.0f), glm::vec3(loc[0], loc[1], loc[2]));
            m = glm::rotate(m, rot[2], glm::vec3(0.0f, 0.0f, 1.0f));
            m = glm::rotate(m, rot[1], glm::vec3(0.0f, 1.0f, 0.0f));
            m = glm::rotate(m, rot[0], glm::vec3(1.0f, 0.0f, 0.0f));
            m = glm::scale(m, glm::vec3(sz[0], sz[1], sz[2]));
            return m;
        };
        glm::mat4 world = localFromOb(obBlk);
        uint64_t pPtr = bf.readPtr("Object", obBlk->dataOffset, "parent");
        int guard = 0;
        while (const auto* pBlk = bf.findBlockByAddr(pPtr)) {
            if (++guard > 32) break;
            world = localFromOb(pBlk) * world;
            pPtr = bf.readPtr("Object", pBlk->dataOffset, "parent");
        }
        return world;
    };

    // [FIX-123] 1. Extract Native Blender Armature Hierarchy (bArmature -> Bone::childbase -> Bone::arm_mat[4][4])
    std::unordered_map<std::string, int> boneNameToIdx;
    std::unordered_map<std::string, int> boneNameLowerToIdx;
    {
        struct ArmInst { const BlendBlock* arBlk; glm::mat4 obmat; };
        std::vector<ArmInst> armInsts;
        for (const auto& blk : bf.getBlocks()) {
            if (blk.code != "OB") continue;
            if (bf.readI16("Object", blk.dataOffset, "type", 0) != 25) continue; // 25 == OB_ARMATURE
            const auto* arBlk = bf.findBlockByAddr(bf.readPtr("Object", blk.dataOffset, "data"));
            if (arBlk && arBlk->code == "AR") {
                armInsts.push_back({ arBlk, computeObjectWorldMatrix(&blk) });
            }
        }
        if (armInsts.empty()) {
            for (const auto& blk : bf.getBlocks()) {
                if (blk.code == "AR") armInsts.push_back({ &blk, glm::mat4(1.0f) });
            }
        }

        // Walk the first valid Armature (primary rig)
        if (!armInsts.empty()) {
            const auto& arm = armInsts.front();
            size_t bbOff = 0, bbSz = 0;
            if (bf.getFieldSpan("bArmature", arm.arBlk->dataOffset, "bonebase", bbOff, bbSz) && bbSz >= bf.getPointerSize()) {
                auto walkBoneList = [&](auto&& self, uint64_t bonePtr, int parentIdx, int depth) -> void {
                    if (depth > 96) return;
                    int siblingGuard = 0;
                    while (const auto* bBlk = bf.findBlockByAddr(bonePtr)) {
                        if (++siblingGuard > 2048 || outData.bones.size() >= 1024) break;
                        const size_t bo = bBlk->dataOffset;
                        std::string bName = bf.readString("Bone", bo, "name");
                        if (bName.empty()) bName = "Bone_" + std::to_string(outData.bones.size());

                        glm::mat4 armMat(1.0f);
                        float am16[16] = {};
                        if (bf.readF32Array("Bone", bo, "arm_mat", am16, 16)) {
                            const glm::mat4 cand = glm::make_mat4(am16);
                            if (std::abs(glm::determinant(glm::mat3(cand))) > 1e-8f) {
                                armMat = cand;
                            } else {
                                float ah[3] = { 0, 0, 0 };
                                bf.readF32Array("Bone", bo, "arm_head", ah, 3);
                                armMat = glm::translate(glm::mat4(1.0f), glm::vec3(ah[0], ah[1], ah[2]));
                            }
                        } else {
                            float ah[3] = { 0, 0, 0 };
                            bf.readF32Array("Bone", bo, "arm_head", ah, 3);
                            armMat = glm::translate(glm::mat4(1.0f), glm::vec3(ah[0], ah[1], ah[2]));
                        }

                        glm::mat4 bindW = arm.obmat * armMat;
                        bindW[3] = glm::vec4(glm::vec3(bindW[3]) * importScale, 1.0f);

                        Model::ImportedBone ib{};
                        ib.name              = bName;
                        ib.parentIndex       = parentIdx;
                        ib.bindWorldMatrix   = bindW;
                        ib.localRestPos      = glm::vec3(bindW[3]);
                        const float det      = glm::determinant(glm::mat3(bindW));
                        ib.inverseBindMatrix = (std::abs(det) > 1e-7f) ? glm::inverse(bindW) : glm::mat4(1.0f);

                        const int myIdx = static_cast<int>(outData.bones.size());
                        outData.bones.push_back(std::move(ib));
                        if (boneNameToIdx.find(bName) == boneNameToIdx.end()) boneNameToIdx[bName] = myIdx;
                        const std::string lowB = ToLowerStr(bName);
                        if (boneNameLowerToIdx.find(lowB) == boneNameLowerToIdx.end()) boneNameLowerToIdx[lowB] = myIdx;

                        size_t cbOff = 0, cbSz = 0;
                        if (bf.getFieldSpan("Bone", bo, "childbase", cbOff, cbSz) && cbSz >= bf.getPointerSize()) {
                            const uint64_t childFirst = bf.readPtrAt(cbOff);
                            if (childFirst != 0) self(self, childFirst, myIdx, depth + 1);
                        }
                        bonePtr = bf.readPtr("Bone", bo, "next");
                    }
                };
                const uint64_t firstRootBone = bf.readPtrAt(bbOff);
                if (firstRootBone != 0) walkBoneList(walkBoneList, firstRootBone, -1, 0);
            }
        }
    }

    // Gather all Mesh Object instances (OB type==1 -> ME); fallback to standalone ME blocks if no OB_MESH exists
    struct MeshInstance {
        const BlendBlock* obBlk = nullptr;
        const BlendBlock* meBlk = nullptr;
        glm::mat4         obmat = glm::mat4(1.0f);
    };
    std::vector<MeshInstance> instances;
    for (const auto& blk : bf.getBlocks()) {
        if (blk.code != "OB") continue;
        const int16_t obType = bf.readI16("Object", blk.dataOffset, "type", 0);
        if (obType != 1) continue; // 1 == OB_MESH
        const uint64_t dataPtr = bf.readPtr("Object", blk.dataOffset, "data");
        const auto* meBlk = bf.findBlockByAddr(dataPtr);
        if (!meBlk || meBlk->code != "ME") continue;
        instances.push_back({ &blk, meBlk, computeObjectWorldMatrix(&blk) });
    }
    if (instances.empty()) {
        for (const auto& blk : bf.getBlocks()) {
            if (blk.code == "ME") instances.push_back({ nullptr, &blk, glm::mat4(1.0f) });
        }
    }
    if (instances.empty()) {
        outData.errorMessage = "No mesh objects found inside .blend file: " + filepath;
        return false;
    }

    struct Bucket {
        std::vector<Vertex>   verts;
        std::vector<uint32_t> indices;
    };
    std::vector<Bucket> buckets;
    std::unordered_map<uint64_t, size_t> matAddrToSlot;
    // [FIX-123] Pending Shape Key deltas indexed by (bucketIdx, localBucketVert) -> resolved after flattening!
    struct PendingMorphDelta { size_t bucketIdx; uint32_t localVert; glm::vec3 dPos; };
    std::unordered_map<std::string, std::vector<PendingMorphDelta>> pendingMorphs;
    std::vector<std::string> pendingMorphOrder;

    auto ensureDefaultMatSlot = [&]() -> size_t {
        if (!outData.materials.empty()) return 0;
        BlendCpuMaterial def{};
        def.name = assetName + "_Default";
        outData.materials.push_back(std::move(def));
        buckets.emplace_back();
        return 0;
    };

    for (const auto& inst : instances) {
        const auto* meBlk = inst.meBlk;
        const size_t meOff = meBlk->dataOffset;
        const int32_t totvert = bf.readI32("Mesh", meOff, "totvert", 0);
        const int32_t totpoly = bf.readI32("Mesh", meOff, "totpoly", 0);
        const int32_t totloop = bf.readI32("Mesh", meOff, "totloop", 0);
        if (totvert <= 0 || totpoly <= 0 || totloop <= 0) continue;

        // 1. Register this Mesh's material slots
        const int16_t totcol = bf.readI16("Mesh", meOff, "totcol", 0);
        const uint64_t matPP = bf.readPtr("Mesh", meOff, "mat");
        const auto* matPtrArrBlk = bf.findBlockByAddr(matPP);
        std::vector<size_t> localMatSlotMap;
        const bool isMultiMat = (totcol > 1);
        if (matPtrArrBlk && totcol > 0) {
            localMatSlotMap.resize(static_cast<size_t>(totcol), 0);
            for (int mi = 0; mi < totcol; ++mi) {
                const uint64_t maPtr = bf.readPtrAt(matPtrArrBlk->dataOffset + static_cast<size_t>(mi) * bf.getPointerSize());
                auto it = matAddrToSlot.find(maPtr);
                if (maPtr != 0 && it != matAddrToSlot.end()) {
                    localMatSlotMap[static_cast<size_t>(mi)] = it->second;
                } else {
                    const size_t globalSlot = outData.materials.size();
                    if (maPtr != 0) matAddrToSlot[maPtr] = globalSlot;
                    outData.materials.push_back(parseMaterialBlock(bf.findBlockByAddr(maPtr), globalSlot, isMultiMat));
                    buckets.emplace_back();
                    localMatSlotMap[static_cast<size_t>(mi)] = globalSlot;
                }
            }
        }
        if (localMatSlotMap.empty()) {
            localMatSlotMap.push_back(ensureDefaultMatSlot());
        }

        // 2. Read Vertex Positions (Blender 4.x CustomData "position" OR Blender 2.8-3.6 MVert)
        std::vector<glm::vec3> positions(static_cast<size_t>(totvert), glm::vec3(0.0f));
        bool gotPositions = false;
        if (const auto* posBlk = findCustomDataLayer(meOff, "vdata", "position", 48)) {
            if (posBlk->dataSize >= static_cast<size_t>(totvert) * 12) {
                for (int32_t vi = 0; vi < totvert; ++vi) {
                    const size_t pOff = posBlk->dataOffset + static_cast<size_t>(vi) * 12;
                    glm::vec4 wp = inst.obmat * glm::vec4(bf.readF32At(pOff), bf.readF32At(pOff + 4), bf.readF32At(pOff + 8), 1.0f);
                    positions[static_cast<size_t>(vi)] = glm::vec3(wp) * importScale;
                }
                gotPositions = true;
            }
        }
        if (!gotPositions) {
            const uint64_t mvertPtr = bf.readPtr("Mesh", meOff, "mvert");
            const auto* mvBlk = mvertPtr ? bf.findBlockByAddr(mvertPtr) : findCustomDataLayer(meOff, "vdata", "", 0);
            const auto* mvStruct = bf.findStruct("MVert");
            if (mvBlk && mvStruct && mvBlk->dataSize >= static_cast<size_t>(totvert) * mvStruct->byteSize) {
                for (int32_t vi = 0; vi < totvert; ++vi) {
                    const size_t vOff = mvBlk->dataOffset + static_cast<size_t>(vi) * mvStruct->byteSize;
                    float co[3] = { 0, 0, 0 };
                    bf.readF32Array("MVert", vOff, "co", co, 3);
                    glm::vec4 wp = inst.obmat * glm::vec4(co[0], co[1], co[2], 1.0f);
                    positions[static_cast<size_t>(vi)] = glm::vec3(wp) * importScale;
                }
                gotPositions = true;
            }
        }
        if (!gotPositions) continue;

        // 3. Read Loop Vertex Indices & Face Spans + Material Index per Face (Dual Schema: Blender 4.x & 2.8-3.6)
        std::vector<int32_t> loopVerts(static_cast<size_t>(totloop), 0);
        std::vector<int32_t> faceStarts(static_cast<size_t>(totpoly), 0);
        std::vector<int32_t> faceCounts(static_cast<size_t>(totpoly), 0);
        std::vector<int32_t> faceMats(static_cast<size_t>(totpoly), 0);

        bool gotTopo = false;
        const uint64_t poiPtr = bf.readPtr("Mesh", meOff, "poly_offset_indices");
        const auto* poiBlk    = bf.findBlockByAddr(poiPtr);
        const auto* cvBlk     = findCustomDataLayer(meOff, "ldata", ".corner_vert", -1);
        if (poiBlk && cvBlk &&
            poiBlk->dataSize >= static_cast<size_t>(totpoly + 1) * 4 &&
            cvBlk->dataSize  >= static_cast<size_t>(totloop) * 4) {
            // Blender 4.0-4.5+ modern schema!
            for (int32_t li = 0; li < totloop; ++li) {
                loopVerts[static_cast<size_t>(li)] = bf.readI32At(cvBlk->dataOffset + static_cast<size_t>(li) * 4);
            }
            for (int32_t fi = 0; fi < totpoly; ++fi) {
                const int32_t a = bf.readI32At(poiBlk->dataOffset + static_cast<size_t>(fi) * 4);
                const int32_t b = bf.readI32At(poiBlk->dataOffset + static_cast<size_t>(fi + 1) * 4);
                faceStarts[static_cast<size_t>(fi)] = a;
                faceCounts[static_cast<size_t>(fi)] = std::max(0, b - a);
            }
            if (const auto* matIdxBlk = findCustomDataLayer(meOff, "pdata", "material_index", -1)) {
                if (matIdxBlk->dataSize >= static_cast<size_t>(totpoly) * 4) {
                    for (int32_t fi = 0; fi < totpoly; ++fi) {
                        faceMats[static_cast<size_t>(fi)] = bf.readI32At(matIdxBlk->dataOffset + static_cast<size_t>(fi) * 4);
                    }
                }
            }
            gotTopo = true;
        } else {
            // Blender 2.8-3.6 legacy schema (MPoly + MLoop)!
            const uint64_t mpPtr = bf.readPtr("Mesh", meOff, "mpoly");
            const uint64_t mlPtr = bf.readPtr("Mesh", meOff, "mloop");
            const auto* mpBlk    = mpPtr ? bf.findBlockByAddr(mpPtr) : findCustomDataLayer(meOff, "pdata", "", 25);
            const auto* mlBlk    = mlPtr ? bf.findBlockByAddr(mlPtr) : findCustomDataLayer(meOff, "ldata", "", 26);
            const auto* mpSt     = bf.findStruct("MPoly");
            const auto* mlSt     = bf.findStruct("MLoop");
            if (mpBlk && mlBlk && mpSt && mlSt &&
                mpBlk->dataSize >= static_cast<size_t>(totpoly) * mpSt->byteSize &&
                mlBlk->dataSize >= static_cast<size_t>(totloop) * mlSt->byteSize) {
                for (int32_t li = 0; li < totloop; ++li) {
                    loopVerts[static_cast<size_t>(li)] = bf.readI32("MLoop", mlBlk->dataOffset + static_cast<size_t>(li) * mlSt->byteSize, "v", 0);
                }
                for (int32_t fi = 0; fi < totpoly; ++fi) {
                    const size_t fp = mpBlk->dataOffset + static_cast<size_t>(fi) * mpSt->byteSize;
                    faceStarts[static_cast<size_t>(fi)] = bf.readI32("MPoly", fp, "loopstart", 0);
                    faceCounts[static_cast<size_t>(fi)] = bf.readI32("MPoly", fp, "totloop", 0);
                    faceMats[static_cast<size_t>(fi)]   = bf.readI16("MPoly", fp, "mat_nr", 0);
                }
                gotTopo = true;
            }
        }
        if (!gotTopo) continue;

        // 4. Read Loop UVs (Blender 3.5-4.5+ CD_PROP_FLOAT2 type=49 OR Blender 2.8-3.4 CD_MLOOPUV type=16)
        std::vector<glm::vec2> loopUVs(static_cast<size_t>(totloop), glm::vec2(0.0f));
        if (const auto* uvBlk = findCustomDataLayer(meOff, "ldata", "UV0", 49)) {
            if (uvBlk->dataSize >= static_cast<size_t>(totloop) * 8) {
                for (int32_t li = 0; li < totloop; ++li) {
                    const size_t uOff = uvBlk->dataOffset + static_cast<size_t>(li) * 8;
                    loopUVs[static_cast<size_t>(li)] = glm::vec2(bf.readF32At(uOff), 1.0f - bf.readF32At(uOff + 4));
                }
            }
        } else if (const auto* mluBlk = findCustomDataLayer(meOff, "ldata", "UVMap", 16)) {
            const auto* mluSt = bf.findStruct("MLoopUV");
            if (mluSt && mluBlk->dataSize >= static_cast<size_t>(totloop) * mluSt->byteSize) {
                for (int32_t li = 0; li < totloop; ++li) {
                    float uv[2] = { 0, 0 };
                    bf.readF32Array("MLoopUV", mluBlk->dataOffset + static_cast<size_t>(li) * mluSt->byteSize, "uv", uv, 2);
                    loopUVs[static_cast<size_t>(li)] = glm::vec2(uv[0], 1.0f - uv[1]);
                }
            }
        }

        // 5. Compute Smooth Area-Weighted Vertex Normals across shared vertex indices BEFORE per-loop UV split!
        const bool flipWinding = (glm::determinant(glm::mat3(inst.obmat)) < 0.0f);
        std::vector<glm::vec3> smoothNormals(static_cast<size_t>(totvert), glm::vec3(0.0f));
        for (int32_t fi = 0; fi < totpoly; ++fi) {
            const int32_t start = faceStarts[static_cast<size_t>(fi)];
            const int32_t cnt   = faceCounts[static_cast<size_t>(fi)];
            if (cnt < 3 || start < 0 || start + cnt > totloop) continue;
            const int32_t v0 = loopVerts[static_cast<size_t>(start)];
            if (v0 < 0 || v0 >= totvert) continue;
            for (int32_t k = 1; k + 1 < cnt; ++k) {
                const int32_t v1 = loopVerts[static_cast<size_t>(start + (flipWinding ? (k + 1) : k))];
                const int32_t v2 = loopVerts[static_cast<size_t>(start + (flipWinding ? k : (k + 1)))];
                if (v1 < 0 || v1 >= totvert || v2 < 0 || v2 >= totvert) continue;
                const glm::vec3 fn = glm::cross(
                    positions[static_cast<size_t>(v1)] - positions[static_cast<size_t>(v0)],
                    positions[static_cast<size_t>(v2)] - positions[static_cast<size_t>(v0)]);
                smoothNormals[static_cast<size_t>(v0)] += fn;
                smoothNormals[static_cast<size_t>(v1)] += fn;
                smoothNormals[static_cast<size_t>(v2)] += fn;
            }
        }
        for (auto& n : smoothNormals) {
            const float len = glm::length(n);
            n = (len > 1e-6f && std::isfinite(len)) ? (n / len) : glm::vec3(0.0f, 0.0f, 1.0f);
        }

        // 5B. [FIX-123] Extract Per-Vertex GPU Skinning Weights (MDeformVert + vertex_group_names / Object::defbase)
        std::vector<glm::ivec4> vertBoneIndices(static_cast<size_t>(totvert), glm::ivec4(-1));
        std::vector<glm::vec4>  vertBoneWeights(static_cast<size_t>(totvert), glm::vec4(0.0f));
        if (!outData.bones.empty()) {
            // Read vertex group list from Mesh::vertex_group_names (Blender 3.x-4.x) or Object::defbase (Blender 2.8-2.9)
            std::vector<int> vgroupToBone;
            auto loadDeformGroups = [&](const char* structNm, size_t baseOff, const char* lbField) {
                size_t lbOff = 0, lbSz = 0;
                if (!bf.getFieldSpan(structNm, baseOff, lbField, lbOff, lbSz) || lbSz < bf.getPointerSize()) return;
                uint64_t dgPtr = bf.readPtrAt(lbOff);
                int guard = 0;
                while (const auto* dgBlk = bf.findBlockByAddr(dgPtr)) {
                    if (++guard > 4096) break;
                    const std::string gName = bf.readString("bDeformGroup", dgBlk->dataOffset, "name");
                    int bIdx = -1;
                    auto it = boneNameToIdx.find(gName);
                    if (it != boneNameToIdx.end()) {
                        bIdx = it->second;
                    } else {
                        auto itL = boneNameLowerToIdx.find(ToLowerStr(gName));
                        if (itL != boneNameLowerToIdx.end()) bIdx = itL->second;
                    }
                    vgroupToBone.push_back(bIdx);
                    dgPtr = bf.readPtr("bDeformGroup", dgBlk->dataOffset, "next");
                }
            };
            loadDeformGroups("Mesh", meOff, "vertex_group_names");
            if (vgroupToBone.empty() && inst.obBlk) {
                loadDeformGroups("Object", inst.obBlk->dataOffset, "defbase");
            }

            const auto* dvBlk = findCustomDataLayer(meOff, "vdata", "", 2); // 2 == CD_MDEFORMVERT
            if (!dvBlk) {
                const uint64_t dvertPtr = bf.readPtr("Mesh", meOff, "dvert");
                if (dvertPtr != 0) dvBlk = bf.findBlockByAddr(dvertPtr);
            }
            const auto* dvSt = bf.findStruct("MDeformVert");
            const auto* dwSt = bf.findStruct("MDeformWeight");
            if (!vgroupToBone.empty() && dvBlk && dvSt && dwSt &&
                dvBlk->dataSize >= static_cast<size_t>(totvert) * dvSt->byteSize) {
                std::vector<std::pair<int, float>> wScratch;
                wScratch.reserve(8);
                for (int32_t vi = 0; vi < totvert; ++vi) {
                    const size_t dvOff = dvBlk->dataOffset + static_cast<size_t>(vi) * dvSt->byteSize;
                    const int32_t totw = bf.readI32("MDeformVert", dvOff, "totweight", 0);
                    if (totw <= 0) continue;
                    const uint64_t dwPtr = bf.readPtr("MDeformVert", dvOff, "dw");
                    const auto* dwBlk = bf.findBlockByAddr(dwPtr);
                    if (!dwBlk || dwBlk->dataSize < static_cast<size_t>(totw) * dwSt->byteSize) continue;

                    wScratch.clear();
                    for (int32_t wi = 0; wi < totw; ++wi) {
                        const size_t wOff = dwBlk->dataOffset + static_cast<size_t>(wi) * dwSt->byteSize;
                        const int32_t defNr = bf.readI32("MDeformWeight", wOff, "def_nr", -1);
                        const float   wVal  = bf.readF32("MDeformWeight", wOff, "weight", 0.0f);
                        if (defNr >= 0 && static_cast<size_t>(defNr) < vgroupToBone.size() && wVal > 1e-6f) {
                            const int bIdx = vgroupToBone[static_cast<size_t>(defNr)];
                            if (bIdx >= 0) wScratch.emplace_back(bIdx, wVal);
                        }
                    }
                    if (!wScratch.empty()) {
                        std::sort(wScratch.begin(), wScratch.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
                        int idx4[4] = { -1, -1, -1, -1 };
                        float w4[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                        float sum = 0.0f;
                        const size_t cnt = std::min<size_t>(4, wScratch.size());
                        for (size_t k = 0; k < cnt; ++k) {
                            idx4[k] = std::min(wScratch[k].first, static_cast<int>(MAX_SKIN_BONES_PER_ACTOR - 1));
                            w4[k]   = wScratch[k].second;
                            sum    += w4[k];
                        }
                        if (sum > 1e-6f) {
                            const float inv = 1.0f / sum;
                            vertBoneIndices[static_cast<size_t>(vi)] = glm::ivec4(idx4[0], idx4[1], idx4[2], idx4[3]);
                            vertBoneWeights[static_cast<size_t>(vi)] = glm::vec4(w4[0] * inv, w4[1] * inv, w4[2] * inv, w4[3] * inv);
                            outData.skinnedVertexCount++;
                        }
                    }
                }
            }
        }

        // Check if this Mesh has Shape Keys (Mesh::key -> Key -> KeyBlock) so we track emitted vertex mapping only when needed!
        const uint64_t keyPtr = bf.readPtr("Mesh", meOff, "key");
        const auto* keyBlk = bf.findBlockByAddr(keyPtr);
        std::vector<std::vector<std::pair<size_t, uint32_t>>> vertToEmitted;
        if (keyBlk && keyBlk->code == "KE") {
            vertToEmitted.resize(static_cast<size_t>(totvert));
        }

        // 6. Emit Triangulated Faces into Per-Material Buckets (with GPU Skinning Weights & Shape Key vertex tracking)
        for (int32_t fi = 0; fi < totpoly; ++fi) {
            const int32_t start = faceStarts[static_cast<size_t>(fi)];
            const int32_t cnt   = faceCounts[static_cast<size_t>(fi)];
            if (cnt < 3 || start < 0 || start + cnt > totloop) continue;

            const int32_t rawMat = faceMats[static_cast<size_t>(fi)];
            const size_t localSlot = (rawMat >= 0 && static_cast<size_t>(rawMat) < localMatSlotMap.size())
                ? static_cast<size_t>(rawMat) : 0;
            const size_t bIdx = localMatSlotMap[localSlot];
            auto& b = buckets[bIdx];

            const uint32_t baseV = static_cast<uint32_t>(b.verts.size());
            bool faceValid = true;
            for (int32_t k = 0; k < cnt; ++k) {
                const int32_t lIdx = start + k;
                const int32_t vIdx = loopVerts[static_cast<size_t>(lIdx)];
                if (vIdx < 0 || vIdx >= totvert) { faceValid = false; break; }
                Vertex v{};
                v.pos         = positions[static_cast<size_t>(vIdx)];
                v.normal      = smoothNormals[static_cast<size_t>(vIdx)];
                v.texCoord    = loopUVs[static_cast<size_t>(lIdx)];
                v.color       = glm::vec3(1.0f);
                v.boneIndices = vertBoneIndices[static_cast<size_t>(vIdx)];
                v.boneWeights = vertBoneWeights[static_cast<size_t>(vIdx)];
                const uint32_t localVertIdx = static_cast<uint32_t>(b.verts.size());
                b.verts.push_back(v);
                if (!vertToEmitted.empty()) {
                    vertToEmitted[static_cast<size_t>(vIdx)].emplace_back(bIdx, localVertIdx);
                }
            }
            if (!faceValid) {
                b.verts.resize(baseV);
                continue;
            }
            for (int32_t k = 1; k + 1 < cnt; ++k) {
                b.indices.push_back(baseV);
                b.indices.push_back(baseV + static_cast<uint32_t>(flipWinding ? (k + 1) : k));
                b.indices.push_back(baseV + static_cast<uint32_t>(flipWinding ? k : (k + 1)));
            }
        }

        // 7. [FIX-123] Extract Blender Shape Keys (Key -> KeyBlock[1..N] sparse deltas relative to KeyBlock[0] Basis!)
        if (keyBlk && keyBlk->code == "KE" && !vertToEmitted.empty()) {
            size_t kbLbOff = 0, kbLbSz = 0;
            if (bf.getFieldSpan("Key", keyBlk->dataOffset, "block", kbLbOff, kbLbSz) && kbLbSz >= bf.getPointerSize()) {
                uint64_t kbPtr = bf.readPtrAt(kbLbOff);
                const BlendBlock* basisDataBlk = nullptr;
                int kbIdx = 0;
                const glm::mat3 obRotScale = glm::mat3(inst.obmat);

                while (const auto* kb = bf.findBlockByAddr(kbPtr)) {
                    if (kbIdx > 512) break;
                    const int32_t totelem = bf.readI32("KeyBlock", kb->dataOffset, "totelem", 0);
                    const uint64_t dPtr   = bf.readPtr("KeyBlock", kb->dataOffset, "data");
                    const auto* dBlk      = bf.findBlockByAddr(dPtr);
                    std::string kbName    = bf.readString("KeyBlock", kb->dataOffset, "name");
                    if (kbName.empty()) kbName = "ShapeKey_" + std::to_string(kbIdx);

                    if (kbIdx == 0) {
                        if (dBlk && totelem == totvert && dBlk->dataSize >= static_cast<size_t>(totvert) * 12) {
                            basisDataBlk = dBlk;
                        }
                    } else if (basisDataBlk && dBlk && totelem == totvert && dBlk->dataSize >= static_cast<size_t>(totvert) * 12) {
                        std::vector<PendingMorphDelta>* targetVec = nullptr;
                        for (int32_t vi = 0; vi < totvert; ++vi) {
                            const size_t bOff = basisDataBlk->dataOffset + static_cast<size_t>(vi) * 12;
                            const size_t tOff = dBlk->dataOffset + static_cast<size_t>(vi) * 12;
                            const glm::vec3 dLocal(
                                bf.readF32At(tOff + 0) - bf.readF32At(bOff + 0),
                                bf.readF32At(tOff + 4) - bf.readF32At(bOff + 4),
                                bf.readF32At(tOff + 8) - bf.readF32At(bOff + 8));
                            if (glm::dot(dLocal, dLocal) < 1e-10f) continue;
                            const glm::vec3 dWorld = obRotScale * dLocal * importScale;
                            const auto& refs = vertToEmitted[static_cast<size_t>(vi)];
                            if (refs.empty()) continue;
                            if (!targetVec) {
                                auto& vec = pendingMorphs[kbName];
                                if (vec.empty()) pendingMorphOrder.push_back(kbName);
                                targetVec = &vec;
                            }
                            for (const auto& r : refs) {
                                targetVec->push_back({ r.first, r.second, dWorld });
                            }
                        }
                    }
                    kbPtr = bf.readPtr("KeyBlock", kb->dataOffset, "next");
                    ++kbIdx;
                }
            }
        }
        outData.meshObjectCount++;
    }

    // Flatten per-material buckets -> unified Vertex/Index buffer + SubMeshes
    size_t totalV = 0, totalI = 0;
    for (const auto& b : buckets) { totalV += b.verts.size(); totalI += b.indices.size(); }
    if (totalV == 0 || totalI == 0) {
        outData.errorMessage = "Blender .blend file produced 0 triangles: " + filepath;
        return false;
    }

    std::vector<uint32_t> bucketBaseVert(buckets.size(), 0u);
    outData.vertices.reserve(totalV);
    outData.indices.reserve(totalI);
    for (size_t bi = 0; bi < buckets.size(); ++bi) {
        const auto& b = buckets[bi];
        if (b.indices.empty()) continue;
        const uint32_t baseV  = static_cast<uint32_t>(outData.vertices.size());
        const uint32_t firstI = static_cast<uint32_t>(outData.indices.size());
        bucketBaseVert[bi]    = baseV;
        outData.vertices.insert(outData.vertices.end(), b.verts.begin(), b.verts.end());
        for (uint32_t idx : b.indices) outData.indices.push_back(baseV + idx);

        Model::SubMesh sm{};
        sm.firstIndex = firstI;
        sm.indexCount = static_cast<uint32_t>(b.indices.size());
        sm.materialID = static_cast<uint32_t>(bi);
        if (bi < outData.materials.size()) {
            const auto& m = outData.materials[bi];
            sm.name          = m.name;
            sm.baseColor     = m.baseColor;
            sm.metallic      = m.metallic;
            sm.roughness     = m.roughness;
            sm.alphaMode     = m.alphaMode;
            sm.alphaCutoff   = m.alphaCutoff;
            sm.doubleSided   = m.doubleSided;
            sm.albedoTexPath = m.albedoDiskPath;
        }
        outData.subMeshes.push_back(std::move(sm));
    }

    // Finalize sparse Model::MorphTarget entries from collected KeyBlock deltas
    for (const auto& mName : pendingMorphOrder) {
        const auto& entries = pendingMorphs[mName];
        if (entries.empty()) continue;
        Model::MorphTarget mt{};
        mt.name = mName;
        mt.vertexIndices.reserve(entries.size());
        mt.posDeltas.reserve(entries.size());
        for (const auto& e : entries) {
            if (e.bucketIdx < bucketBaseVert.size()) {
                mt.vertexIndices.push_back(bucketBaseVert[e.bucketIdx] + e.localVert);
                mt.posDeltas.push_back(e.dPos);
            }
        }
        if (!mt.vertexIndices.empty()) outData.morphs.push_back(std::move(mt));
    }
    outData.shapeKeyCount = static_cast<uint32_t>(outData.morphs.size());

    outData.normReport = GltfCpuLoader::NormalizeImportedGeometry(outData.vertices, outData.bones, outData.morphs, autoNormalize, 1.75f);

    auto t1 = std::chrono::high_resolution_clock::now();
    outData.parseTimeMs = std::chrono::duration<float, std::milli>(t1 - t0).count();
    return true;
}

} // namespace Cogent::Resources
