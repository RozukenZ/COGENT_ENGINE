#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "DeltaPatcher.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <unordered_map>

namespace Cogent::Tools {

namespace {

inline uint32_t RotL32(uint32_t v, int c) noexcept {
    return (v << c) | (v >> (32 - c));
}

inline uint32_t LoadLE32(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
          (static_cast<uint32_t>(p[1]) << 8) |
          (static_cast<uint32_t>(p[2]) << 16) |
          (static_cast<uint32_t>(p[3]) << 24);
}

inline void StoreLE32(uint8_t* p, uint32_t v) noexcept {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

inline void AppendU16(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

inline void AppendU32(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

inline bool ReadU16(const std::vector<uint8_t>& buf, size_t& cursor, uint16_t& out) noexcept {
    if (cursor + 2 > buf.size()) return false;
    out = static_cast<uint16_t>(buf[cursor]) | (static_cast<uint16_t>(buf[cursor + 1]) << 8);
    cursor += 2;
    return true;
}

inline bool ReadU32(const std::vector<uint8_t>& buf, size_t& cursor, uint32_t& out) noexcept {
    if (cursor + 4 > buf.size()) return false;
    out = LoadLE32(buf.data() + cursor);
    cursor += 4;
    return true;
}

inline void QuarterRound(uint32_t& a, uint32_t& b, uint32_t& c, uint32_t& d) noexcept {
    a += b; d ^= a; d = RotL32(d, 16);
    c += d; b ^= c; b = RotL32(b, 12);
    a += b; d ^= a; d = RotL32(d, 8);
    c += d; b ^= c; b = RotL32(b, 7);
}

// Keyed 64-bit authentication tag bound to (key, nonce, plaintext, crc32)
uint64_t ComputeKeyedAuthTag64(const ChaCha20Cipher::Key256& key,
                               const ChaCha20Cipher::Nonce96& nonce,
                               const uint8_t* plaintext,
                               size_t len,
                               uint32_t crc32) noexcept {
    // Derive one-time auth key from ChaCha20 block counter 0 (RFC 8439 style separation from counter >= 1)
    uint8_t otk[64];
    ChaCha20Cipher::GenerateBlock(key, nonce, 0u, otk);
    uint64_t h1 = 14695981039346656037ULL;
    uint64_t h2 = 0x9E3779B97F4A7C15ULL;
    for (int i = 0; i < 32; ++i) {
        h1 ^= otk[i];      h1 *= 1099511628211ULL;
        h2 ^= otk[32 + i]; h2 *= 0xBF58476D1CE4E5B9ULL;
    }
    for (size_t i = 0; i < len; ++i) {
        h1 ^= plaintext[i];
        h1 *= 1099511628211ULL;
        h2 ^= (static_cast<uint64_t>(plaintext[i]) + (i & 0xFFu));
        h2 = (h2 << 7) | (h2 >> 57);
    }
    h1 ^= static_cast<uint64_t>(crc32) | (static_cast<uint64_t>(len) << 32);
    h1 ^= h2;
    h1 = (h1 ^ (h1 >> 30)) * 0xBF58476D1CE4E5B9ULL;
    h1 = (h1 ^ (h1 >> 27)) * 0x94D049BB133111EBULL;
    return h1 ^ (h1 >> 31);
}

bool ReadAllBytes(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return false;
    in.seekg(0, std::ios::end);
    const auto sz = in.tellg();
    if (sz < 0) return false;
    in.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(sz));
    if (sz > 0) in.read(reinterpret_cast<char*>(out.data()), sz);
    return static_cast<bool>(in) || sz == 0;
}

bool WriteAllBytes(const std::string& path, const std::vector<uint8_t>& data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;
    if (!data.empty()) {
        out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    }
    return static_cast<bool>(out);
}

} // namespace

// ============================================================================
// 1. IEEE 802.3 CRC32
// ============================================================================
uint32_t ComputeCRC32(const uint8_t* data, size_t len) noexcept {
    static const std::array<uint32_t, 256> kTable = []() {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256u; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            t[i] = c;
        }
        return t;
    }();

    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc = kTable[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}

// ============================================================================
// 2. RFC 8439 ChaCha20 Stream Cipher + Authenticated Envelope
// ============================================================================
ChaCha20Cipher::Key256 ChaCha20Cipher::DeriveKey256(const std::string& passphrase) noexcept {
    Key256 key{};
    uint64_t state[4] = {
        0x243F6A8885A308D3ULL,
        0x13198A2E03707344ULL,
        0xA4093822299F31D0ULL,
        0x082EFA98EC4E6C89ULL
    };
    for (size_t i = 0; i < passphrase.size(); ++i) {
        const uint64_t b = static_cast<uint8_t>(passphrase[i]);
        state[i & 3u] ^= (b + 0x9E3779B97F4A7C15ULL + (i << 8));
        state[i & 3u] *= 0xBF58476D1CE4E5B9ULL;
        state[(i + 1u) & 3u] ^= (state[i & 3u] >> 29);
    }
    for (int r = 0; r < 64; ++r) {
        for (int k = 0; k < 4; ++k) {
            state[k] = (state[k] ^ (state[k] >> 30)) * 0xBF58476D1CE4E5B9ULL;
            state[k] = (state[k] ^ (state[k] >> 27)) * 0x94D049BB133111EBULL;
            state[k] ^= state[(k + 1) & 3] + static_cast<uint64_t>(r);
        }
    }
    for (int k = 0; k < 4; ++k) {
        StoreLE32(&key[k * 8],     static_cast<uint32_t>(state[k] & 0xFFFFFFFFULL));
        StoreLE32(&key[k * 8 + 4], static_cast<uint32_t>(state[k] >> 32));
    }
    // Mix one full ChaCha20 round for uniform diffusion
    Nonce96 zeroNonce{};
    uint8_t block[64];
    GenerateBlock(key, zeroNonce, 1u, block);
    for (size_t i = 0; i < 32; ++i) {
        key[i] ^= block[i] ^ block[32 + i];
    }
    return key;
}

ChaCha20Cipher::Nonce96 ChaCha20Cipher::MakeNonce96(uint64_t salt, uint32_t entryIndex, uint64_t payloadHash) noexcept {
    Nonce96 n{};
    uint64_t a = salt ^ (payloadHash * 0x9E3779B97F4A7C15ULL);
    uint32_t b = entryIndex ^ static_cast<uint32_t>(payloadHash >> 32);
    StoreLE32(&n[0], static_cast<uint32_t>(a & 0xFFFFFFFFULL));
    StoreLE32(&n[4], static_cast<uint32_t>(a >> 32));
    StoreLE32(&n[8], b);
    return n;
}

void ChaCha20Cipher::GenerateBlock(const Key256& key, const Nonce96& nonce, uint32_t counter, uint8_t outBlock[64]) noexcept {
    // RFC 8439 Section 2.3 initial state matrix
    uint32_t state[16] = {
        0x61707865u, 0x3320646Eu, 0x79622D32u, 0x6B206574u, // "expand 32-byte k"
        LoadLE32(&key[0]),  LoadLE32(&key[4]),  LoadLE32(&key[8]),  LoadLE32(&key[12]),
        LoadLE32(&key[16]), LoadLE32(&key[20]), LoadLE32(&key[24]), LoadLE32(&key[28]),
        counter,
        LoadLE32(&nonce[0]), LoadLE32(&nonce[4]), LoadLE32(&nonce[8])
    };

    uint32_t w[16];
    std::memcpy(w, state, sizeof(w));

    // 20 rounds = 10 double-rounds (4 column + 4 diagonal quarter-rounds)
    for (int i = 0; i < 10; ++i) {
        QuarterRound(w[0], w[4], w[8],  w[12]);
        QuarterRound(w[1], w[5], w[9],  w[13]);
        QuarterRound(w[2], w[6], w[10], w[14]);
        QuarterRound(w[3], w[7], w[11], w[15]);

        QuarterRound(w[0], w[5], w[10], w[15]);
        QuarterRound(w[1], w[6], w[11], w[12]);
        QuarterRound(w[2], w[7], w[8],  w[13]);
        QuarterRound(w[3], w[4], w[9],  w[14]);
    }

    for (int i = 0; i < 16; ++i) {
        StoreLE32(&outBlock[i * 4], w[i] + state[i]);
    }
}

void ChaCha20Cipher::XORStream(const Key256& key, const Nonce96& nonce, uint32_t initialCounter,
                               const uint8_t* in, uint8_t* out, size_t len) noexcept {
    uint8_t block[64];
    uint32_t counter = initialCounter;
    size_t offset = 0;
    while (offset < len) {
        GenerateBlock(key, nonce, counter++, block);
        const size_t chunk = std::min<size_t>(64u, len - offset);
        for (size_t i = 0; i < chunk; ++i) {
            out[offset + i] = in[offset + i] ^ block[i];
        }
        offset += chunk;
    }
}

bool ChaCha20Cipher::EncryptAuthenticated(const std::vector<uint8_t>& plaintext,
                                          const Key256& key,
                                          const Nonce96& nonce,
                                          std::vector<uint8_t>& outSealed) {
    const uint32_t crc = ComputeCRC32(plaintext.data(), plaintext.size());
    const uint64_t tag = ComputeKeyedAuthTag64(key, nonce, plaintext.data(), plaintext.size(), crc);

    // Build [plaintext | crc32 (4B) | tag64 (8B)] and encrypt with counter starting at 1
    std::vector<uint8_t> inner;
    inner.reserve(plaintext.size() + 12u);
    inner.insert(inner.end(), plaintext.begin(), plaintext.end());
    AppendU32(inner, crc);
    AppendU32(inner, static_cast<uint32_t>(tag & 0xFFFFFFFFULL));
    AppendU32(inner, static_cast<uint32_t>(tag >> 32));

    std::vector<uint8_t> cipher(inner.size());
    XORStream(key, nonce, 1u, inner.data(), cipher.data(), inner.size());

    outSealed.clear();
    outSealed.reserve(20u + cipher.size());
    AppendU32(outSealed, CENC_MAGIC);
    outSealed.insert(outSealed.end(), nonce.begin(), nonce.end());
    AppendU32(outSealed, static_cast<uint32_t>(plaintext.size()));
    outSealed.insert(outSealed.end(), cipher.begin(), cipher.end());
    return true;
}

bool ChaCha20Cipher::DecryptAuthenticated(const std::vector<uint8_t>& sealed,
                                          const Key256& key,
                                          std::vector<uint8_t>& outPlaintext) {
    outPlaintext.clear();
    // Minimum size: 4B magic + 12B nonce + 4B plainLen + 12B trailer = 32 bytes
    if (sealed.size() < 32u) return false;
    if (LoadLE32(sealed.data()) != CENC_MAGIC) return false;

    Nonce96 nonce{};
    std::memcpy(nonce.data(), sealed.data() + 4, 12);
    const uint32_t plainLen = LoadLE32(sealed.data() + 16);
    const size_t expectedCipherLen = static_cast<size_t>(plainLen) + 12u;
    if (sealed.size() != 20u + expectedCipherLen) return false;

    std::vector<uint8_t> inner(expectedCipherLen);
    XORStream(key, nonce, 1u, sealed.data() + 20, inner.data(), expectedCipherLen);

    const uint32_t storedCrc = LoadLE32(inner.data() + plainLen);
    const uint64_t storedTag = static_cast<uint64_t>(LoadLE32(inner.data() + plainLen + 4)) |
                               (static_cast<uint64_t>(LoadLE32(inner.data() + plainLen + 8)) << 32);

    const uint32_t actualCrc = ComputeCRC32(inner.data(), plainLen);
    if (actualCrc != storedCrc) return false;

    const uint64_t actualTag = ComputeKeyedAuthTag64(key, nonce, inner.data(), plainLen, actualCrc);
    if (actualTag != storedTag) return false;

    outPlaintext.assign(inner.begin(), inner.begin() + plainLen);
    return true;
}

// ============================================================================
// 3. O(1) Adler-32 Rolling Hash
// ============================================================================
RollingHashAdler32::RollingHashAdler32(size_t windowLen) noexcept
    : m_windowLen(std::max<size_t>(1u, windowLen)) {}

void RollingHashAdler32::reset(const uint8_t* windowData, size_t len) noexcept {
    m_windowLen = std::max<size_t>(1u, len);
    uint32_t s1 = 1u;
    uint32_t s2 = 0u;
    for (size_t i = 0; i < len; ++i) {
        s1 = (s1 + windowData[i]) % MOD_ADLER;
        s2 = (s2 + s1) % MOD_ADLER;
    }
    m_s1 = s1;
    m_s2 = s2;
}

uint32_t RollingHashAdler32::roll(uint8_t outByte, uint8_t inByte) noexcept {
    // O(1) incremental window slide:
    //   s1' = (s1 - b_out + b_in) mod M
    //   s2' = (s2 - L * b_out + s1' - 1) mod M   (exact match with Adler-32 seed s1_0 = 1!)
    const uint32_t outV = static_cast<uint32_t>(outByte);
    const uint32_t inV  = static_cast<uint32_t>(inByte);
    const uint32_t Lmod = static_cast<uint32_t>(m_windowLen % MOD_ADLER);

    m_s1 = (m_s1 + MOD_ADLER - outV + inV) % MOD_ADLER;
    const uint32_t removeTerm = (Lmod * outV) % MOD_ADLER;
    m_s2 = (m_s2 + MOD_ADLER - removeTerm + m_s1 + MOD_ADLER - 1u) % MOD_ADLER;
    return value();
}

uint32_t RollingHashAdler32::ComputeBlock(const uint8_t* data, size_t len) noexcept {
    RollingHashAdler32 rh(len);
    rh.reset(data, len);
    return rh.value();
}

// ============================================================================
// 4. Binary Delta Patcher (Rolling-Hash VCDIFF-Style COPY / INSERT)
// ============================================================================
namespace {
static constexpr uint8_t OP_COPY   = 0x01u;
static constexpr uint8_t OP_INSERT = 0x02u;
} // namespace

bool BinaryDeltaPatcher::CreatePatch(const std::vector<uint8_t>& oldData,
                                     const std::vector<uint8_t>& newData,
                                     std::vector<uint8_t>& outPatch,
                                     DeltaPatchStats* outStats,
                                     size_t blockSize) {
    blockSize = std::clamp<size_t>(blockSize, 16u, 1024u);
    const uint32_t oldCrc = ComputeCRC32(oldData.data(), oldData.size());
    const uint32_t newCrc = ComputeCRC32(newData.data(), newData.size());

    // Index non-overlapping blocks of oldData by Adler-32 rolling hash (cap 8 offsets per hash -> O(N))
    std::unordered_map<uint32_t, std::vector<uint32_t>> blockIndex;
    if (oldData.size() >= blockSize) {
        blockIndex.reserve(oldData.size() / blockSize + 16u);
        for (size_t off = 0; off + blockSize <= oldData.size(); off += blockSize) {
            const uint32_t h = RollingHashAdler32::ComputeBlock(oldData.data() + off, blockSize);
            auto& bucket = blockIndex[h];
            if (bucket.size() < 8u) {
                bucket.push_back(static_cast<uint32_t>(off));
            }
        }
    }

    std::vector<uint8_t> opStream;
    opStream.reserve(newData.size() / 4u + 64u);
    uint32_t opCount      = 0;
    size_t   copyOps      = 0;
    size_t   insertOps    = 0;
    size_t   copiedBytes  = 0;
    size_t   insertedBytes = 0;

    size_t pendingInsertStart = 0;
    size_t pendingInsertLen   = 0;

    auto flushInsert = [&]() {
        if (pendingInsertLen == 0) return;
        opStream.push_back(OP_INSERT);
        AppendU32(opStream, static_cast<uint32_t>(pendingInsertLen));
        opStream.insert(opStream.end(),
                        newData.begin() + static_cast<std::ptrdiff_t>(pendingInsertStart),
                        newData.begin() + static_cast<std::ptrdiff_t>(pendingInsertStart + pendingInsertLen));
        ++opCount;
        ++insertOps;
        insertedBytes += pendingInsertLen;
        pendingInsertLen = 0;
    };

    const size_t newLen = newData.size();
    const size_t oldLen = oldData.size();
    size_t pos = 0;

    if (!blockIndex.empty() && newLen >= blockSize) {
        RollingHashAdler32 rh(blockSize);
        bool hashValid = false;

        while (pos + blockSize <= newLen) {
            if (!hashValid) {
                rh.reset(newData.data() + pos, blockSize);
                hashValid = true;
            }
            const uint32_t h = rh.value();
            auto it = blockIndex.find(h);

            size_t bestOff = 0;
            size_t bestLen = 0;
            if (it != blockIndex.end()) {
                for (uint32_t candOff : it->second) {
                    const size_t srcOff = static_cast<size_t>(candOff);
                    if (std::memcmp(oldData.data() + srcOff, newData.data() + pos, blockSize) == 0) {
                        size_t len = blockSize;
                        const size_t maxFwd = std::min(oldLen - srcOff, newLen - pos);
                        while (len < maxFwd && oldData[srcOff + len] == newData[pos + len]) {
                            ++len;
                        }
                        if (len > bestLen) {
                            bestLen = len;
                            bestOff = srcOff;
                        }
                    }
                }
            }

            if (bestLen >= blockSize) {
                // Also extend backward into pendingInsert if bytes immediately before match!
                while (pendingInsertLen > 0 && bestOff > 0 &&
                       oldData[bestOff - 1] == newData[pos - 1]) {
                    --bestOff;
                    --pos;
                    ++bestLen;
                    --pendingInsertLen;
                }
                flushInsert();

                opStream.push_back(OP_COPY);
                AppendU32(opStream, static_cast<uint32_t>(bestOff));
                AppendU32(opStream, static_cast<uint32_t>(bestLen));
                ++opCount;
                ++copyOps;
                copiedBytes += bestLen;

                pos += bestLen;
                hashValid = false;
            } else {
                if (pendingInsertLen == 0) pendingInsertStart = pos;
                ++pendingInsertLen;
                if (pos + blockSize < newLen) {
                    rh.roll(newData[pos], newData[pos + blockSize]);
                } else {
                    hashValid = false;
                }
                ++pos;
            }
        }
    }

    // Remaining tail bytes
    if (pos < newLen) {
        if (pendingInsertLen == 0) pendingInsertStart = pos;
        pendingInsertLen += (newLen - pos);
    }
    flushInsert();

    // Assemble final CPAT header (28 bytes) + opStream
    outPatch.clear();
    outPatch.reserve(28u + opStream.size());
    AppendU32(outPatch, CPAT_MAGIC);
    AppendU16(outPatch, CPAT_VERSION);
    AppendU16(outPatch, 0u); // flags
    AppendU32(outPatch, static_cast<uint32_t>(oldLen));
    AppendU32(outPatch, static_cast<uint32_t>(newLen));
    AppendU32(outPatch, oldCrc);
    AppendU32(outPatch, newCrc);
    AppendU32(outPatch, opCount);
    outPatch.insert(outPatch.end(), opStream.begin(), opStream.end());

    if (outStats) {
        outStats->oldBytes      = oldLen;
        outStats->newBytes      = newLen;
        outStats->patchBytes    = outPatch.size();
        outStats->copyOps       = copyOps;
        outStats->insertOps     = insertOps;
        outStats->copiedBytes   = copiedBytes;
        outStats->insertedBytes = insertedBytes;
        outStats->oldCRC32      = oldCrc;
        outStats->newCRC32      = newCrc;
        outStats->patchRatioPct = (newLen > 0)
            ? (static_cast<float>(outPatch.size()) * 100.0f / static_cast<float>(newLen))
            : 0.0f;
    }
    return true;
}

bool BinaryDeltaPatcher::ApplyPatch(const std::vector<uint8_t>& oldData,
                                    const std::vector<uint8_t>& patchData,
                                    std::vector<uint8_t>& outNewData) {
    outNewData.clear();
    if (patchData.size() < 28u) return false;

    size_t cursor = 0;
    uint32_t magic = 0, oldSize = 0, newSize = 0, oldCrc = 0, newCrc = 0, opCount = 0;
    uint16_t version = 0, flags = 0;
    if (!ReadU32(patchData, cursor, magic) || magic != CPAT_MAGIC) return false;
    if (!ReadU16(patchData, cursor, version) || version != CPAT_VERSION) return false;
    if (!ReadU16(patchData, cursor, flags)) return false;
    (void)flags;
    if (!ReadU32(patchData, cursor, oldSize) || oldData.size() != static_cast<size_t>(oldSize)) return false;
    if (!ReadU32(patchData, cursor, newSize)) return false;
    if (!ReadU32(patchData, cursor, oldCrc)) return false;
    if (!ReadU32(patchData, cursor, newCrc)) return false;
    if (!ReadU32(patchData, cursor, opCount)) return false;

    // Verify source file matches expected base CRC32
    if (ComputeCRC32(oldData.data(), oldData.size()) != oldCrc) return false;

    outNewData.reserve(newSize);
    for (uint32_t i = 0; i < opCount; ++i) {
        if (cursor >= patchData.size()) {
            outNewData.clear();
            return false;
        }
        const uint8_t op = patchData[cursor++];
        if (op == OP_COPY) {
            uint32_t srcOff = 0, len = 0;
            if (!ReadU32(patchData, cursor, srcOff) || !ReadU32(patchData, cursor, len)) {
                outNewData.clear();
                return false;
            }
            if (static_cast<size_t>(srcOff) + static_cast<size_t>(len) > oldData.size() ||
                outNewData.size() + static_cast<size_t>(len) > static_cast<size_t>(newSize)) {
                outNewData.clear();
                return false;
            }
            outNewData.insert(outNewData.end(),
                              oldData.begin() + static_cast<std::ptrdiff_t>(srcOff),
                              oldData.begin() + static_cast<std::ptrdiff_t>(srcOff + len));
        } else if (op == OP_INSERT) {
            uint32_t len = 0;
            if (!ReadU32(patchData, cursor, len)) {
                outNewData.clear();
                return false;
            }
            if (cursor + static_cast<size_t>(len) > patchData.size() ||
                outNewData.size() + static_cast<size_t>(len) > static_cast<size_t>(newSize)) {
                outNewData.clear();
                return false;
            }
            outNewData.insert(outNewData.end(),
                              patchData.begin() + static_cast<std::ptrdiff_t>(cursor),
                              patchData.begin() + static_cast<std::ptrdiff_t>(cursor + len));
            cursor += static_cast<size_t>(len);
        } else {
            outNewData.clear();
            return false;
        }
    }

    if (cursor != patchData.size() || outNewData.size() != static_cast<size_t>(newSize)) {
        outNewData.clear();
        return false;
    }
    if (ComputeCRC32(outNewData.data(), outNewData.size()) != newCrc) {
        outNewData.clear();
        return false;
    }
    return true;
}

bool BinaryDeltaPatcher::CreatePatchFile(const std::string& oldFilePath,
                                         const std::string& newFilePath,
                                         const std::string& patchFilePath,
                                         DeltaPatchStats* outStats,
                                         size_t blockSize) {
    std::vector<uint8_t> oldBytes, newBytes, patchBytes;
    if (!ReadAllBytes(oldFilePath, oldBytes)) return false;
    if (!ReadAllBytes(newFilePath, newBytes)) return false;
    if (!CreatePatch(oldBytes, newBytes, patchBytes, outStats, blockSize)) return false;
    return WriteAllBytes(patchFilePath, patchBytes);
}

bool BinaryDeltaPatcher::ApplyPatchFile(const std::string& oldFilePath,
                                        const std::string& patchFilePath,
                                        const std::string& outNewFilePath) {
    std::vector<uint8_t> oldBytes, patchBytes, newBytes;
    if (!ReadAllBytes(oldFilePath, oldBytes)) return false;
    if (!ReadAllBytes(patchFilePath, patchBytes)) return false;
    if (!ApplyPatch(oldBytes, patchBytes, newBytes)) return false;
    return WriteAllBytes(outNewFilePath, newBytes);
}

} // namespace Cogent::Tools
