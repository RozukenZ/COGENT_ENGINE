#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "CPakArchive.hpp"
#include "../Tools/DeltaPatcher.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <fstream>

namespace Cogent::Tools {

uint64_t CPakArchive::HashFNV1a(const uint8_t* data, size_t len) {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint64_t>(data[i]);
        h *= 1099511628211ULL;
    }
    return h;
}

std::vector<uint8_t> CPakArchive::CompressLZ(const std::vector<uint8_t>& src) {
    if (src.empty()) return {};
    std::vector<uint8_t> out;
    out.reserve(src.size());

    std::vector<int> head(4096, -1);
    size_t i = 0;
    const size_t n = src.size();

    while (i < n) {
        size_t flagPos = out.size();
        out.push_back(0);
        uint8_t flags = 0;

        for (int bit = 0; bit < 8 && i < n; ++bit) {
            int bestLen = 0;
            int bestDist = 0;

            if (i + 3 <= n) {
                uint32_t h = ((static_cast<uint32_t>(src[i]) << 8) ^
                              (static_cast<uint32_t>(src[i + 1]) << 4) ^
                               static_cast<uint32_t>(src[i + 2])) & 4095u;
                int cand = head[h];
                head[h] = static_cast<int>(i);

                if (cand >= 0 && i > static_cast<size_t>(cand) && (i - static_cast<size_t>(cand)) <= 4095) {
                    size_t dist = i - static_cast<size_t>(cand);
                    size_t maxLen = std::min<size_t>(18, n - i);
                    size_t len = 0;
                    while (len < maxLen && src[static_cast<size_t>(cand) + len] == src[i + len]) {
                        ++len;
                    }
                    if (len >= 3) {
                        bestLen = static_cast<int>(len);
                        bestDist = static_cast<int>(dist);
                    }
                }
            }

            if (bestLen >= 3) {
                flags |= static_cast<uint8_t>(1u << bit);
                uint8_t b0 = static_cast<uint8_t>(bestDist & 0xFF);
                uint8_t b1 = static_cast<uint8_t>((((bestDist >> 8) & 0x0F) << 4) | ((bestLen - 3) & 0x0F));
                out.push_back(b0);
                out.push_back(b1);
                for (int k = 1; k < bestLen && (i + k + 3) <= n; ++k) {
                    uint32_t hk = ((static_cast<uint32_t>(src[i + k]) << 8) ^
                                   (static_cast<uint32_t>(src[i + k + 1]) << 4) ^
                                    static_cast<uint32_t>(src[i + k + 2])) & 4095u;
                    head[hk] = static_cast<int>(i + k);
                }
                i += static_cast<size_t>(bestLen);
            } else {
                out.push_back(src[i]);
                ++i;
            }
        }
        out[flagPos] = flags;
    }

    return out;
}

bool CPakArchive::DecompressLZ(const std::vector<uint8_t>& src, size_t expectedRawSize, std::vector<uint8_t>& dst) {
    dst.clear();
    dst.reserve(expectedRawSize);
    size_t i = 0;
    const size_t n = src.size();

    while (i < n && dst.size() < expectedRawSize) {
        uint8_t flags = src[i++];
        for (int bit = 0; bit < 8 && i < n && dst.size() < expectedRawSize; ++bit) {
            if ((flags & (1u << bit)) == 0) {
                dst.push_back(src[i++]);
            } else {
                if (i + 2 > n) return false;
                uint8_t b0 = src[i++];
                uint8_t b1 = src[i++];
                size_t dist = static_cast<size_t>(b0) | (static_cast<size_t>((b1 >> 4) & 0x0F) << 8);
                size_t len  = static_cast<size_t>(b1 & 0x0F) + 3;
                if (dist == 0 || dist > dst.size()) return false;
                size_t start = dst.size() - dist;
                for (size_t k = 0; k < len && dst.size() < expectedRawSize; ++k) {
                    dst.push_back(dst[start + k]);
                }
            }
        }
    }
    return dst.size() == expectedRawSize;
}

void CPakArchive::Clear() {
    m_staged.clear();
    m_loadedIndex.clear();
    m_loadedFilePath.clear();
}

void CPakArchive::SetEncryptionKey(const std::string& passphrase) {
    if (passphrase.empty()) {
        ClearEncryptionKey();
        return;
    }
    const auto derived = ChaCha20Cipher::DeriveKey256(passphrase);
    std::memcpy(m_encryptionKey, derived.data(), 32u);
    m_hasEncryptionKey = true;
}

void CPakArchive::ClearEncryptionKey() {
    std::memset(m_encryptionKey, 0, sizeof(m_encryptionKey));
    m_hasEncryptionKey = false;
}

bool CPakArchive::IsArchiveEncrypted() const noexcept {
    for (const auto& kv : m_loadedIndex) {
        if ((kv.second.flags & CPAK_FLAG_ENCRYPTED) != 0u) return true;
    }
    return false;
}

void CPakArchive::AddEntry(const std::string& virtualPath, const std::vector<uint8_t>& rawData, bool compress, uint16_t extraFlags) {
    StagedEntry e;
    e.path = virtualPath;
    std::replace(e.path.begin(), e.path.end(), '\\', '/');
    e.rawData = rawData;
    e.compress = compress;
    e.extraFlags = extraFlags;
    m_staged.push_back(std::move(e));
}

void CPakArchive::AddTextEntry(const std::string& virtualPath, const std::string& text, bool compress, uint16_t extraFlags) {
    std::vector<uint8_t> bytes(text.begin(), text.end());
    AddEntry(virtualPath, bytes, compress, extraFlags);
}

bool CPakArchive::SaveToFile(const std::string& filePath, uint64_t* outRawBytes, uint64_t* outCompBytes) const {
    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;

    uint32_t magic = CPAK_MAGIC;
    uint16_t ver = CPAK_VERSION;
    uint16_t rsv = 0;
    uint32_t count = static_cast<uint32_t>(m_staged.size());
    uint64_t tableOffset = 0;

    out.write(reinterpret_cast<const char*>(&magic), sizeof(magic));
    out.write(reinterpret_cast<const char*>(&ver), sizeof(ver));
    out.write(reinterpret_cast<const char*>(&rsv), sizeof(rsv));
    out.write(reinterpret_cast<const char*>(&count), sizeof(count));
    out.write(reinterpret_cast<const char*>(&tableOffset), sizeof(tableOffset));

    std::vector<CPakEntryMeta> metas;
    metas.reserve(m_staged.size());

    uint64_t rawSum = 0;
    uint64_t compSum = 0;

    // [FIX-96] Per-archive salt for unique 96-bit ChaCha20 nonces across entries
    const uint64_t archiveSalt = static_cast<uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count()) ^
        (static_cast<uint64_t>(m_staged.size()) * 0x9E3779B97F4A7C15ULL);
    ChaCha20Cipher::Key256 keyArr{};
    if (m_hasEncryptionKey) {
        std::memcpy(keyArr.data(), m_encryptionKey, 32u);
    }

    uint32_t entryIdx = 0;
    for (const auto& s : m_staged) {
        CPakEntryMeta meta;
        meta.path = s.path;
        meta.rawSize = static_cast<uint32_t>(s.rawData.size());
        meta.fnv1aHash = HashFNV1a(s.rawData.data(), s.rawData.size());
        meta.dataOffset = static_cast<uint64_t>(out.tellp());
        meta.flags = s.extraFlags;

        const std::vector<uint8_t>* payload = &s.rawData;
        std::vector<uint8_t> compressed;
        if (s.compress && s.rawData.size() >= 64) {
            compressed = CompressLZ(s.rawData);
            if (compressed.size() + 8 < s.rawData.size()) {
                payload = &compressed;
                meta.flags |= CPAK_FLAG_COMPRESSED;
            }
        }

        std::vector<uint8_t> encrypted;
        if (m_hasEncryptionKey) {
            const auto nonce = ChaCha20Cipher::MakeNonce96(archiveSalt, entryIdx, meta.fnv1aHash);
            ChaCha20Cipher::EncryptAuthenticated(*payload, keyArr, nonce, encrypted);
            payload = &encrypted;
            meta.flags |= CPAK_FLAG_ENCRYPTED;
        }
        ++entryIdx;

        meta.compSize = static_cast<uint32_t>(payload->size());
        if (!payload->empty()) {
            out.write(reinterpret_cast<const char*>(payload->data()), static_cast<std::streamsize>(payload->size()));
        }

        rawSum += meta.rawSize;
        compSum += meta.compSize;
        metas.push_back(std::move(meta));
    }

    tableOffset = static_cast<uint64_t>(out.tellp());
    for (const auto& m : metas) {
        uint32_t plen = static_cast<uint32_t>(m.path.size());
        out.write(reinterpret_cast<const char*>(&plen), sizeof(plen));
        out.write(m.path.data(), static_cast<std::streamsize>(plen));
        out.write(reinterpret_cast<const char*>(&m.rawSize), sizeof(m.rawSize));
        out.write(reinterpret_cast<const char*>(&m.compSize), sizeof(m.compSize));
        out.write(reinterpret_cast<const char*>(&m.fnv1aHash), sizeof(m.fnv1aHash));
        out.write(reinterpret_cast<const char*>(&m.flags), sizeof(m.flags));
        out.write(reinterpret_cast<const char*>(&m.dataOffset), sizeof(m.dataOffset));
    }

    out.seekp(12, std::ios::beg);
    out.write(reinterpret_cast<const char*>(&tableOffset), sizeof(tableOffset));
    out.close();

    if (outRawBytes) *outRawBytes = rawSum;
    if (outCompBytes) *outCompBytes = compSum;
    return true;
}

bool CPakArchive::LoadFromFile(const std::string& filePath) {
    m_loadedIndex.clear();
    m_loadedFilePath.clear();

    std::ifstream in(filePath, std::ios::binary);
    if (!in.is_open()) return false;

    uint32_t magic = 0;
    uint16_t ver = 0, rsv = 0;
    uint32_t count = 0;
    uint64_t tableOffset = 0;

    in.read(reinterpret_cast<char*>(&magic), sizeof(magic));
    in.read(reinterpret_cast<char*>(&ver), sizeof(ver));
    in.read(reinterpret_cast<char*>(&rsv), sizeof(rsv));
    in.read(reinterpret_cast<char*>(&count), sizeof(count));
    in.read(reinterpret_cast<char*>(&tableOffset), sizeof(tableOffset));

    if (!in || magic != CPAK_MAGIC || ver != CPAK_VERSION || count > 200000) return false;

    in.seekg(static_cast<std::streamoff>(tableOffset), std::ios::beg);
    for (uint32_t i = 0; i < count; ++i) {
        CPakEntryMeta m;
        uint32_t plen = 0;
        in.read(reinterpret_cast<char*>(&plen), sizeof(plen));
        if (!in || plen > 2048) return false;
        m.path.resize(plen);
        in.read(&m.path[0], static_cast<std::streamsize>(plen));
        in.read(reinterpret_cast<char*>(&m.rawSize), sizeof(m.rawSize));
        in.read(reinterpret_cast<char*>(&m.compSize), sizeof(m.compSize));
        in.read(reinterpret_cast<char*>(&m.fnv1aHash), sizeof(m.fnv1aHash));
        in.read(reinterpret_cast<char*>(&m.flags), sizeof(m.flags));
        in.read(reinterpret_cast<char*>(&m.dataOffset), sizeof(m.dataOffset));
        if (!in) return false;
        m_loadedIndex[m.path] = std::move(m);
    }

    m_loadedFilePath = filePath;
    return true;
}

bool CPakArchive::HasEntry(const std::string& virtualPath) const {
    return m_loadedIndex.find(virtualPath) != m_loadedIndex.end();
}

bool CPakArchive::ReadEntry(const std::string& virtualPath, std::vector<uint8_t>& outData) const {
    auto it = m_loadedIndex.find(virtualPath);
    if (it == m_loadedIndex.end()) return false;
    const auto& m = it->second;

    std::ifstream in(m_loadedFilePath, std::ios::binary);
    if (!in.is_open()) return false;
    in.seekg(static_cast<std::streamoff>(m.dataOffset), std::ios::beg);

    std::vector<uint8_t> disk(m.compSize);
    if (m.compSize > 0) {
        in.read(reinterpret_cast<char*>(disk.data()), static_cast<std::streamsize>(m.compSize));
        if (!in) return false;
    }

    // [FIX-96] Decrypt & authenticate ChaCha20 payload when CPAK_FLAG_ENCRYPTED is set
    if ((m.flags & CPAK_FLAG_ENCRYPTED) != 0) {
        if (!m_hasEncryptionKey) {
            outData.clear();
            return false;
        }
        ChaCha20Cipher::Key256 keyArr{};
        std::memcpy(keyArr.data(), m_encryptionKey, 32u);
        std::vector<uint8_t> decrypted;
        if (!ChaCha20Cipher::DecryptAuthenticated(disk, keyArr, decrypted)) {
            outData.clear();
            return false;
        }
        disk = std::move(decrypted);
    }

    if ((m.flags & CPAK_FLAG_COMPRESSED) != 0) {
        if (!DecompressLZ(disk, m.rawSize, outData)) return false;
    } else {
        outData = std::move(disk);
    }

    if (HashFNV1a(outData.data(), outData.size()) != m.fnv1aHash) {
        outData.clear();
        return false;
    }
    return true;
}

bool CPakArchive::ReadTextEntry(const std::string& virtualPath, std::string& outText) const {
    std::vector<uint8_t> bytes;
    if (!ReadEntry(virtualPath, bytes)) return false;
    outText.assign(bytes.begin(), bytes.end());
    return true;
}

std::vector<std::string> CPakArchive::ListEntries() const {
    std::vector<std::string> out;
    out.reserve(m_loadedIndex.size());
    for (const auto& [k, v] : m_loadedIndex) out.push_back(k);
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace Cogent::Tools
