#pragma once
#include "duckdb/storage/buffer_manager.hpp"
#include <algorithm>
#include <map>
#include <mutex>
#include <string>
#include <tuple>
#include <vector>

namespace duckdb {
namespace anofox {
namespace dedupe {
struct EmbeddingKey {
    std::string revision, role, transform, text;
    bool truncate = true, singleton = true;
    bool operator<(const EmbeddingKey &other) const {
        return std::tie(revision,role,transform,text,truncate,singleton) <
               std::tie(other.revision,other.role,other.transform,other.text,other.truncate,other.singleton);
    }
};
// One execution owns this cache. All cache allocations are covered by its
// reservation, including keys, container nodes and vector capacity. Copies
// returned to the caller belong to its separately reserved tile workspace.
// Eviction uses key order, so timing and lookup frequency do not choose victims.
class EmbeddingCache {
    struct Entry {
        std::vector<float> vector;
        size_t bytes;
        bool truncated;
    };
    BufferManager &manager;
    const size_t budget;
    size_t used = 0, evictions = 0;
    bool reserved=false;
    std::map<EmbeddingKey,Entry> entries;
    mutable std::mutex mutex;
    static size_t Bytes(const EmbeddingKey &key, const std::vector<float> &value) {
        // Four links plus alignment/allocator bookkeeping fit within this
        // conservative node allowance on the supported 64-bit platforms.
        return sizeof(std::pair<const EmbeddingKey,Entry>)+128+
            key.revision.capacity()+key.role.capacity()+key.transform.capacity()+key.text.capacity()+4+
            value.capacity()*sizeof(float);
    }
public:
    EmbeddingCache(BufferManager &manager, size_t requested)
        : manager(manager), budget(std::min(requested,size_t(128)*1024*1024)) {
    }
    EmbeddingCache(const EmbeddingCache &) = delete;
    EmbeddingCache &operator=(const EmbeddingCache &) = delete;
    ~EmbeddingCache() {
        entries.clear();
        if (reserved) manager.FreeReservedMemory(budget);
    }
    size_t Evictions() const { std::lock_guard<std::mutex> guard(mutex); return evictions; }
    size_t BudgetBytes() const { return budget; }
    size_t UsedBytes() const { std::lock_guard<std::mutex> guard(mutex); return used; }
    bool Find(const EmbeddingKey &key, std::vector<float> &result, bool *truncated = nullptr) const {
        std::lock_guard<std::mutex> guard(mutex);
        auto entry=entries.find(key);
        if (entry==entries.end()) return false;
        result=entry->second.vector;
        if (truncated) *truncated=entry->second.truncated;
        return true;
    }
    void Insert(const EmbeddingKey &key, const std::vector<float> &vector, bool truncated = false) {
        const auto bytes=Bytes(key,vector);
        if (bytes>budget) return; // caller deterministically recomputes on miss
        std::lock_guard<std::mutex> guard(mutex);
        if (entries.find(key)!=entries.end()) return;
        if (!reserved) { manager.ReserveMemory(budget); reserved=true; }
        while (used>budget-bytes) {
            auto victim=entries.begin();
            used-=victim->second.bytes;
            entries.erase(victim); ++evictions;
        }
        entries.emplace(key,Entry {vector,bytes,truncated});
        used+=bytes;
    }
};
} // namespace dedupe
} // namespace anofox
} // namespace duckdb
