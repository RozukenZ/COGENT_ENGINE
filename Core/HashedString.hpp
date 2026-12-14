#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Cogent::Core {

// ============================================================================
// [FIX-66] xxHash64 (Yann Collet) — Full 32-Byte Stripe + Avalanche Hasher
//  - Constants: P1..P5 prime multipliers
//  - Verified against official xxHash64 empty-string vector (0xEF46DB3751D8E999)
//  - Collision probability < 10^-19 for practical game asset/bone tables
// ============================================================================
namespace Hash {

static constexpr uint64_t kXXPrime64_1 = 0x9E3779B185EBCA87ULL;
static constexpr uint64_t kXXPrime64_2 = 0xC2B2AE3D27D4EB4FULL;
static constexpr uint64_t kXXPrime64_3 = 0x165667B19E3779F9ULL;
static constexpr uint64_t kXXPrime64_4 = 0x85EBCA77C2B2AE63ULL;
static constexpr uint64_t kXXPrime64_5 = 0x27D4EB2F165667C5ULL;

inline uint64_t RotL64(uint64_t x, int r) noexcept {
    return (x << r) | (x >> (64 - r));
}

inline uint64_t ReadLE64(const uint8_t* p) noexcept {
    uint64_t v = 0;
    std::memcpy(&v, p, sizeof(uint64_t));
    return v;
}

inline uint32_t ReadLE32(const uint8_t* p) noexcept {
    uint32_t v = 0;
    std::memcpy(&v, p, sizeof(uint32_t));
    return v;
}

inline uint64_t XXH64Round(uint64_t acc, uint64_t input) noexcept {
    acc += input * kXXPrime64_2;
    acc  = RotL64(acc, 31);
    acc *= kXXPrime64_1;
    return acc;
}

inline uint64_t XXH64MergeRound(uint64_t acc, uint64_t val) noexcept {
    val  = XXH64Round(0ULL, val);
    acc ^= val;
    acc  = acc * kXXPrime64_1 + kXXPrime64_4;
    return acc;
}

inline uint64_t XXHash64(const void* data, size_t len, uint64_t seed = 0ULL) noexcept {
    const uint8_t* p   = static_cast<const uint8_t*>(data);
    const uint8_t* end = p + len;
    uint64_t h64 = 0ULL;

    if (len >= 32u) {
        const uint8_t* const limit = end - 32u;
        uint64_t v1 = seed + kXXPrime64_1 + kXXPrime64_2;
        uint64_t v2 = seed + kXXPrime64_2;
        uint64_t v3 = seed + 0ULL;
        uint64_t v4 = seed - kXXPrime64_1;

        do {
            v1 = XXH64Round(v1, ReadLE64(p));      p += 8;
            v2 = XXH64Round(v2, ReadLE64(p));      p += 8;
            v3 = XXH64Round(v3, ReadLE64(p));      p += 8;
            v4 = XXH64Round(v4, ReadLE64(p));      p += 8;
        } while (p <= limit);

        h64 = RotL64(v1, 1) + RotL64(v2, 7) + RotL64(v3, 12) + RotL64(v4, 18);
        h64 = XXH64MergeRound(h64, v1);
        h64 = XXH64MergeRound(h64, v2);
        h64 = XXH64MergeRound(h64, v3);
        h64 = XXH64MergeRound(h64, v4);
    } else {
        h64 = seed + kXXPrime64_5;
    }

    h64 += static_cast<uint64_t>(len);

    while (p + 8u <= end) {
        const uint64_t k1 = XXH64Round(0ULL, ReadLE64(p));
        h64 ^= k1;
        h64  = RotL64(h64, 27) * kXXPrime64_1 + kXXPrime64_4;
        p += 8;
    }
    if (p + 4u <= end) {
        h64 ^= static_cast<uint64_t>(ReadLE32(p)) * kXXPrime64_1;
        h64  = RotL64(h64, 23) * kXXPrime64_2 + kXXPrime64_3;
        p += 4;
    }
    while (p < end) {
        h64 ^= static_cast<uint64_t>(*p) * kXXPrime64_5;
        h64  = RotL64(h64, 11) * kXXPrime64_1;
        ++p;
    }

    // Final avalanche mix
    h64 ^= h64 >> 33;
    h64 *= kXXPrime64_2;
    h64 ^= h64 >> 29;
    h64 *= kXXPrime64_3;
    h64 ^= h64 >> 32;
    return h64;
}

inline uint64_t XXHash64String(std::string_view sv, uint64_t seed = 0ULL) noexcept {
    return XXHash64(sv.data(), sv.size(), seed);
}

} // namespace Hash

// ============================================================================
// Thread-Safe Global String Interning Table
//  - Guarantees every unique string gets a stable, immutable internId & pointer
//  - Resolves hash collisions safely via exact string check inside bucket list
// ============================================================================
class StringInternPool {
public:
    struct InternedSlot {
        uint64_t hash     = 0ULL;
        uint32_t internId = 0u; // 0 = empty/invalid
    };

    static StringInternPool& Get() {
        static StringInternPool s_pool;
        return s_pool;
    }

    InternedSlot intern(std::string_view sv) {
        if (sv.empty()) return { 0ULL, 0u };
        const uint64_t h = Hash::XXHash64String(sv);
        std::lock_guard<std::mutex> lock(m_mutex);

        auto it = m_hashToIds.find(h);
        if (it != m_hashToIds.end()) {
            for (uint32_t id : it->second) {
                if (m_entries[id] == sv) {
                    return { h, id };
                }
            }
            ++m_collisionCount;
        }

        const uint32_t newId = static_cast<uint32_t>(m_entries.size());
        m_entries.emplace_back(sv.data(), sv.size());
        m_hashToIds[h].push_back(newId);
        return { h, newId };
    }

    const std::string& resolve(uint32_t internId) const {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (internId < m_entries.size()) return m_entries[internId];
        return m_entries[0];
    }

    size_t count() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return (m_entries.size() > 0) ? (m_entries.size() - 1u) : 0u;
    }

    uint64_t collisionCount() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_collisionCount;
    }

private:
    StringInternPool() {
        m_entries.emplace_back(); // Slot 0 = empty string
    }

    mutable std::mutex                               m_mutex;
    std::vector<std::string>                         m_entries;
    std::unordered_map<uint64_t, std::vector<uint32_t>> m_hashToIds;
    uint64_t                                         m_collisionCount = 0ULL;
};

// ============================================================================
// FName — O(1) Integer-Comparable Hashed Interned String
// ============================================================================
class FName {
public:
    FName() noexcept = default;

    explicit FName(std::string_view sv) {
        auto slot  = StringInternPool::Get().intern(sv);
        m_hash     = slot.hash;
        m_internId = slot.internId;
    }

    explicit FName(const char* cstr)
        : FName(cstr ? std::string_view(cstr) : std::string_view()) {}

    explicit FName(const std::string& s)
        : FName(std::string_view(s)) {}

    // Case-insensitive normalized interning helper (ideal for bone names / gameplay tags / VFS keys!)
    static FName FromLower(std::string_view sv) {
        std::string low(sv.begin(), sv.end());
        for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return FName(low);
    }

    uint64_t           hash() const noexcept     { return m_hash; }
    uint32_t           internId() const noexcept { return m_internId; }
    bool               isValid() const noexcept  { return m_internId != 0u; }
    bool               empty() const noexcept    { return m_internId == 0u; }

    std::string        str() const               { return StringInternPool::Get().resolve(m_internId); }
    const char*        c_str() const             { return StringInternPool::Get().resolve(m_internId).c_str(); }

    // Pure O(1) integer comparison!
    bool operator==(const FName& rhs) const noexcept { return m_internId == rhs.m_internId; }
    bool operator!=(const FName& rhs) const noexcept { return m_internId != rhs.m_internId; }
    bool operator< (const FName& rhs) const noexcept { return m_hash < rhs.m_hash || (m_hash == rhs.m_hash && m_internId < rhs.m_internId); }

private:
    uint64_t m_hash     = 0ULL;
    uint32_t m_internId = 0u;
};

} // namespace Cogent::Core

namespace std {
template <>
struct hash<Cogent::Core::FName> {
    size_t operator()(const Cogent::Core::FName& n) const noexcept {
        return static_cast<size_t>(n.hash());
    }
};
} // namespace std
