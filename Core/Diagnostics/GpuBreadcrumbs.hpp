#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace Cogent::Diagnostics {

// ============================================================================
// [FIX-67] GPU Crash Breadcrumbs Ring Buffer (Zero-Heap Checkpoint Tracker)
//  - Records every RenderGraph pass begin/end, QueueSubmit, and Present
//  - Fixed 64-entry ring buffer: zero heap allocations on hot path!
//  - Automatically dumps chronological pass history to dump/ on VK_ERROR_DEVICE_LOST
// ============================================================================

enum class BreadcrumbPhase : uint8_t {
    PassBegin   = 0,
    PassEnd     = 1,
    QueueSubmit = 2,
    Present     = 3,
    DeviceLost  = 4
};

inline const char* BreadcrumbPhaseName(BreadcrumbPhase p) {
    switch (p) {
        case BreadcrumbPhase::PassBegin:   return "PASS_BEGIN";
        case BreadcrumbPhase::PassEnd:     return "PASS_END";
        case BreadcrumbPhase::QueueSubmit: return "QUEUE_SUBMIT";
        case BreadcrumbPhase::Present:     return "PRESENT";
        case BreadcrumbPhase::DeviceLost:  return "DEVICE_LOST";
        default:                           return "UNKNOWN";
    }
}

struct GpuBreadcrumbEntry {
    uint64_t        frameIndex = 0;
    uint32_t        sequenceId = 0;
    uint32_t        passIndex  = 0;
    BreadcrumbPhase phase      = BreadcrumbPhase::PassBegin;
    char            passName[48]{};
    char            detail[48]{};
};

class GpuBreadcrumbs {
public:
    static constexpr size_t kRingCapacity = 64u;

    static GpuBreadcrumbs& Get() {
        static GpuBreadcrumbs s_inst;
        return s_inst;
    }

    void reset() {
        m_writeSeq.store(0u, std::memory_order_relaxed);
        m_frameIndex.store(0u, std::memory_order_relaxed);
        for (auto& e : m_ring) e = GpuBreadcrumbEntry{};
    }

    void beginFrame(uint64_t frameIdx) {
        m_frameIndex.store(frameIdx, std::memory_order_relaxed);
    }

    uint32_t push(BreadcrumbPhase phase, const char* passName, uint32_t passIdx = 0u, const char* detail = "") {
        const uint32_t seq = m_writeSeq.fetch_add(1u, std::memory_order_relaxed);
        auto& slot = m_ring[seq % kRingCapacity];
        slot.frameIndex = m_frameIndex.load(std::memory_order_relaxed);
        slot.sequenceId = seq + 1u;
        slot.passIndex  = passIdx;
        slot.phase      = phase;
        copyFixed(slot.passName, sizeof(slot.passName), passName);
        copyFixed(slot.detail,   sizeof(slot.detail),   detail);
        return slot.sequenceId;
    }

    uint32_t totalWritten() const {
        return m_writeSeq.load(std::memory_order_relaxed);
    }

    // Returns up to `maxCount` most recent entries in chronological order (oldest -> newest)
    std::vector<GpuBreadcrumbEntry> readRecent(size_t maxCount = kRingCapacity) const {
        const uint32_t total = m_writeSeq.load(std::memory_order_relaxed);
        const size_t avail   = std::min<size_t>(total, kRingCapacity);
        const size_t n       = std::min<size_t>(avail, maxCount);
        std::vector<GpuBreadcrumbEntry> out;
        out.reserve(n);
        if (n == 0) return out;
        const uint32_t startSeq = total - static_cast<uint32_t>(n);
        for (size_t i = 0; i < n; ++i) {
            out.push_back(m_ring[(startSeq + static_cast<uint32_t>(i)) % kRingCapacity]);
        }
        return out;
    }

    std::string formatReport(size_t maxLines = 16u) const {
        auto entries = readRecent(maxLines);
        std::ostringstream oss;
        oss << "GPU Breadcrumbs (total=" << totalWritten() << ", showing last " << entries.size() << "/" << kRingCapacity << "):";
        for (const auto& e : entries) {
            oss << "\n  [#" << e.sequenceId << " F" << e.frameIndex
                << " P" << e.passIndex << "] " << BreadcrumbPhaseName(e.phase)
                << " : " << e.passName;
            if (e.detail[0] != '\0') oss << " (" << e.detail << ")";
        }
        return oss.str();
    }

    // Writes full 64-entry breadcrumb timeline into dump/ on VK_ERROR_DEVICE_LOST
    bool writeDeviceLostDump(const std::string& dumpFilePath, const std::string& reason = "VK_ERROR_DEVICE_LOST") const {
        try {
            std::filesystem::path p(dumpFilePath);
            if (p.has_parent_path()) {
                std::filesystem::create_directories(p.parent_path());
            }
            std::ofstream out(dumpFilePath, std::ios::trunc);
            if (!out.is_open()) return false;
            out << "=== COGENT ENGINE GPU CRASH BREADCRUMBS DUMP ===\n";
            out << "Reason: " << reason << "\n";
            out << "Last Frame: " << m_frameIndex.load(std::memory_order_relaxed) << "\n";
            out << formatReport(kRingCapacity) << "\n";
            out.flush();
            return static_cast<bool>(out);
        } catch (...) {
            return false;
        }
    }

private:
    static void copyFixed(char* dst, size_t cap, const char* src) {
        if (!dst || cap == 0) return;
        if (!src) { dst[0] = '\0'; return; }
        size_t i = 0;
        for (; i + 1 < cap && src[i] != '\0'; ++i) dst[i] = src[i];
        dst[i] = '\0';
    }

    std::array<GpuBreadcrumbEntry, kRingCapacity> m_ring{};
    std::atomic<uint32_t>                         m_writeSeq{ 0u };
    std::atomic<uint64_t>                         m_frameIndex{ 0u };
};

} // namespace Cogent::Diagnostics
