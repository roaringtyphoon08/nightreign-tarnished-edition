#pragma once
#include "mapped_arena.h"
#include <deque>
#include <vector>
#include <cstring>

namespace chr::render {
// Single CPU worker only. Cache owned bytes, never read write-combined GPU
// memory. Eviction drops only the CPU comparison copy; GPU slices stay alive.
// Do not use for WORLD eye rings: those slices are modified after publication.
class ImmutableGeometryCache {
public:
    explicit ImmutableGeometryCache(size_t budget = 64u * 1024u * 1024u) : budget_(budget) {}
    template<class Append>
    bool Upload(const void* source, uint32_t bytes, ArenaSlice& out, Append append) noexcept {
        out = {};
        if (!source || !bytes) return false;
        const auto* data = static_cast<const uint8_t*>(source);
        uint64_t hash = 14695981039346656037ull;
        for (uint32_t i = 0; i < bytes; ++i) { hash ^= data[i]; hash *= 1099511628211ull; }
        for (const auto& entry : entries_) {
            if (entry.hash == hash && entry.bytes.size() == bytes && !memcmp(entry.bytes.data(), data, bytes)) {
                out = entry.slice; ++hits_; return true;
            }
        }
        if (!append(source, bytes, out)) return false;
        if (!out.wrapper || out.byteCount != bytes || out.byteOffset % 16) return false;
        if (bytes <= budget_) {
            try {
                while (!entries_.empty() && retained_ > budget_ - bytes) {
                    retained_ -= entries_.front().bytes.size(); entries_.pop_front();
                }
                entries_.push_back({hash, std::vector<uint8_t>(data, data + bytes), out});
                retained_ += bytes;
            } catch (...) { /* Cache allocation is optional; completed GPU upload remains valid. */ }
        }
        return true;
    }
    size_t retainedBytes() const noexcept { return retained_; }
    uint64_t hits() const noexcept { return hits_; }
private:
    struct Entry { uint64_t hash; std::vector<uint8_t> bytes; ArenaSlice slice; };
    const size_t budget_;
    size_t retained_ = 0;
    uint64_t hits_ = 0;
    std::deque<Entry> entries_;
};
}
