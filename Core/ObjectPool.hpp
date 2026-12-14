#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include <string>
#include <cstdint>
#include <unordered_map>
#include <algorithm>

namespace Cogent::Core {

// ============================================================================
// [FIX-62] GENERIC ZERO-ALLOCATION OBJECT POOL (C++ & LUAU EXPOSED)
// Pre-allocated contiguous storage + O(1) free-index stack + generation safety
// Prevents GC/heap allocation stutters for projectiles, enemies, VFX & bullets
// ============================================================================

struct PoolHandle {
    uint32_t index      = UINT32_MAX;
    uint32_t generation = 0;

    bool valid() const { return index != UINT32_MAX; }
    bool operator==(const PoolHandle& o) const { return index == o.index && generation == o.generation; }
    bool operator!=(const PoolHandle& o) const { return !(*this == o); }
};

template <typename T>
class ObjectPool {
public:
    struct Slot {
        T        value{};
        uint32_t generation = 1;
        bool     active     = false;
    };

    explicit ObjectPool(size_t capacity = 0) {
        if (capacity > 0) reserve(capacity);
    }

    // Pre-allocate exact capacity ONCE (zero runtime heap allocations during gameplay!)
    void reserve(size_t capacity) {
        m_slots.clear();
        m_freeList.clear();
        m_slots.resize(capacity);
        m_freeList.reserve(capacity);
        for (size_t i = capacity; i > 0; --i) {
            m_freeList.push_back(static_cast<uint32_t>(i - 1));
        }
        m_activeCount = 0;
        m_peakActive  = 0;
        ++m_allocationCount;
    }

    // O(1) acquire from free-stack; returns invalid handle if pool is exhausted
    PoolHandle acquire(const T& initValue = T{}) {
        if (m_freeList.empty()) {
            return PoolHandle{};
        }
        uint32_t idx = m_freeList.back();
        m_freeList.pop_back();

        Slot& s    = m_slots[idx];
        s.value    = initValue;
        s.active   = true;
        ++m_activeCount;
        ++m_totalAcquires;
        if (m_activeCount > m_peakActive) m_peakActive = m_activeCount;
        return PoolHandle{ idx, s.generation };
    }

    // O(1) safe release with generation guard (rejects stale or double-release!)
    bool release(PoolHandle handle) {
        if (!handle.valid() || handle.index >= m_slots.size()) return false;
        Slot& s = m_slots[handle.index];
        if (!s.active || s.generation != handle.generation) return false;

        s.active = false;
        ++s.generation;
        m_freeList.push_back(handle.index);
        if (m_activeCount > 0) --m_activeCount;
        ++m_totalReleases;
        return true;
    }

    T* get(PoolHandle handle) {
        if (!handle.valid() || handle.index >= m_slots.size()) return nullptr;
        Slot& s = m_slots[handle.index];
        if (!s.active || s.generation != handle.generation) return nullptr;
        return &s.value;
    }

    const T* get(PoolHandle handle) const {
        if (!handle.valid() || handle.index >= m_slots.size()) return nullptr;
        const Slot& s = m_slots[handle.index];
        if (!s.active || s.generation != handle.generation) return nullptr;
        return &s.value;
    }

    void releaseAll() {
        m_freeList.clear();
        for (size_t i = m_slots.size(); i > 0; --i) {
            Slot& s = m_slots[i - 1];
            if (s.active) {
                s.active = false;
                ++s.generation;
                ++m_totalReleases;
            }
            m_freeList.push_back(static_cast<uint32_t>(i - 1));
        }
        m_activeCount = 0;
    }

    size_t   capacity() const        { return m_slots.size(); }
    size_t   activeCount() const     { return m_activeCount; }
    size_t   freeCount() const       { return m_freeList.size(); }
    size_t   peakActiveCount() const { return m_peakActive; }
    uint64_t totalAcquires() const   { return m_totalAcquires; }
    uint64_t totalReleases() const   { return m_totalReleases; }
    uint32_t allocationCount() const { return m_allocationCount; }

private:
    std::vector<Slot>     m_slots;
    std::vector<uint32_t> m_freeList;
    size_t                m_activeCount     = 0;
    size_t                m_peakActive      = 0;
    uint64_t              m_totalAcquires   = 0;
    uint64_t              m_totalReleases   = 0;
    uint32_t              m_allocationCount = 0;
};

// Named Pool Manager exposed directly to Luau scripts (`Pool.create/acquire/release/activeCount`)
class ScriptObjectPoolManager {
public:
    struct Entry {
        int      actorIndex = -1;
        uint32_t tag        = 0;
    };

    void createPool(const std::string& name, size_t capacity) {
        size_t cap = std::clamp<size_t>(capacity, 1u, 65536u);
        auto& pool = m_pools[name];
        pool.reserve(cap);
        m_liveHandles[name].clear();
    }

    // Returns integer slot ID (>= 0) or -1 if pool does not exist / is full
    int acquireSlot(const std::string& name, int actorIndex = -1) {
        auto it = m_pools.find(name);
        if (it == m_pools.end()) return -1;
        PoolHandle h = it->second.acquire(Entry{ actorIndex, 0u });
        if (!h.valid()) return -1;
        m_liveHandles[name][static_cast<int>(h.index)] = h;
        return static_cast<int>(h.index);
    }

    bool releaseSlot(const std::string& name, int slotIndex) {
        auto it = m_pools.find(name);
        if (it == m_pools.end()) return false;
        auto& hmap = m_liveHandles[name];
        auto hit = hmap.find(slotIndex);
        if (hit == hmap.end()) return false;
        bool ok = it->second.release(hit->second);
        hmap.erase(hit);
        return ok;
    }

    size_t activeCount(const std::string& name) const {
        auto it = m_pools.find(name);
        return (it != m_pools.end()) ? it->second.activeCount() : 0u;
    }

    size_t capacity(const std::string& name) const {
        auto it = m_pools.find(name);
        return (it != m_pools.end()) ? it->second.capacity() : 0u;
    }

    void clearAll() {
        m_pools.clear();
        m_liveHandles.clear();
    }

private:
    std::unordered_map<std::string, ObjectPool<Entry>>                    m_pools;
    std::unordered_map<std::string, std::unordered_map<int, PoolHandle>>  m_liveHandles;
};

} // namespace Cogent::Core
