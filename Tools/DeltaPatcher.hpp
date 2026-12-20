#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace Cogent::Tools {

// ============================================================================
// [FIX-96] Binary Delta Patching (Adler-32 Rolling Hash VCDIFF-Style)
//          & RFC 8439 ChaCha20 Stream Encryption + Integrity Verification
// ============================================================================

static constexpr uint32_t CPAT_MAGIC   = 0x54415043u; // "CPAT"
static constexpr uint16_t CPAT_VERSION = 1u;
static constexpr uint32_t CENC_MAGIC   = 0x434E4543u; // "CENC"

// Standard IEEE 802.3 CRC32 (poly 0xEDB88320; CRC32("123456789") == 0xCBF43926)
uint32_t ComputeCRC32(const uint8_t* data, size_t len) noexcept;

// RFC 8439 ChaCha20 20-Round Stream Cipher + Keyed Integrity Tag
class ChaCha20Cipher {
public:
    using Key256  = std::array<uint8_t, 32>;
    using Nonce96 = std::array<uint8_t, 12>;

    // Deterministic 256-bit key derivation from arbitrary user passphrase
    static Key256 DeriveKey256(const std::string& passphrase) noexcept;

    // Deterministic unique 96-bit nonce builder (salt + entryIndex + payloadHash)
    static Nonce96 MakeNonce96(uint64_t salt, uint32_t entryIndex, uint64_t payloadHash) noexcept;

    // RFC 8439 ChaCha20 block & XOR keystream (in-place or out-of-place)
    static void GenerateBlock(const Key256& key, const Nonce96& nonce, uint32_t counter, uint8_t outBlock[64]) noexcept;
    static void XORStream(const Key256& key, const Nonce96& nonce, uint32_t initialCounter,
                          const uint8_t* in, uint8_t* out, size_t len) noexcept;

    // Authenticated encryption envelope:
    // [CENC magic (4B) | Nonce (12B) | PlainLen (4B) | ChaCha20(Plaintext || CRC32 (4B) || KeyedTag64 (8B))]
    static bool EncryptAuthenticated(const std::vector<uint8_t>& plaintext,
                                     const Key256& key,
                                     const Nonce96& nonce,
                                     std::vector<uint8_t>& outSealed);

    static bool DecryptAuthenticated(const std::vector<uint8_t>& sealed,
                                     const Key256& key,
                                     std::vector<uint8_t>& outPlaintext);
};

// O(1)-per-byte Adler-32 Rolling Hash for sliding-window block matching
class RollingHashAdler32 {
public:
    explicit RollingHashAdler32(size_t windowLen = 64) noexcept;

    void     reset(const uint8_t* windowData, size_t len) noexcept;
    uint32_t roll(uint8_t outByte, uint8_t inByte) noexcept;
    uint32_t value() const noexcept { return (m_s2 << 16) | m_s1; }
    size_t   windowSize() const noexcept { return m_windowLen; }

    static uint32_t ComputeBlock(const uint8_t* data, size_t len) noexcept;

private:
    static constexpr uint32_t MOD_ADLER = 65521u;
    size_t   m_windowLen = 64;
    uint32_t m_s1        = 1u;
    uint32_t m_s2        = 0u;
};

struct DeltaPatchStats {
    size_t   oldBytes         = 0;
    size_t   newBytes         = 0;
    size_t   patchBytes       = 0;
    size_t   copyOps          = 0;
    size_t   insertOps        = 0;
    size_t   copiedBytes      = 0;
    size_t   insertedBytes    = 0;
    uint32_t oldCRC32         = 0;
    uint32_t newCRC32         = 0;
    float    patchRatioPct    = 0.0f; // (patchBytes / newBytes) * 100
};

class BinaryDeltaPatcher {
public:
    // Create compact VCDIFF-style binary delta patch (COPY + INSERT opcodes)
    static bool CreatePatch(const std::vector<uint8_t>& oldData,
                            const std::vector<uint8_t>& newData,
                            std::vector<uint8_t>& outPatch,
                            DeltaPatchStats* outStats = nullptr,
                            size_t blockSize = 64);

    // Apply delta patch to oldData -> outNewData with strict CRC32 & bounds validation
    static bool ApplyPatch(const std::vector<uint8_t>& oldData,
                           const std::vector<uint8_t>& patchData,
                           std::vector<uint8_t>& outNewData);

    // File-level helpers for BuildCooker & CLI patch generation
    static bool CreatePatchFile(const std::string& oldFilePath,
                                const std::string& newFilePath,
                                const std::string& patchFilePath,
                                DeltaPatchStats* outStats = nullptr,
                                size_t blockSize = 64);

    static bool ApplyPatchFile(const std::string& oldFilePath,
                               const std::string& patchFilePath,
                               const std::string& outNewFilePath);
};

} // namespace Cogent::Tools
