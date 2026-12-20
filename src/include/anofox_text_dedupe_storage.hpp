#pragma once
#include "duckdb/storage/buffer_manager.hpp"
#include "duckdb/storage/buffer/block_handle.hpp"
#include "duckdb/storage/buffer/buffer_handle.hpp"
#include <cstring>
#include <functional>
#include <limits>
#include <type_traits>

namespace duckdb {
namespace anofox {
namespace dedupe {
namespace storage_detail {
// DuckDB 2.0 makes Ptr read-only. Keep mutation explicit on both host lines.
template <class Handle>
auto Mutable(Handle &handle, int) -> decltype(handle.GetDataMutable()) { return handle.GetDataMutable(); }
template <class Handle>
auto Mutable(Handle &handle, long) -> decltype(handle.Ptr()) { return handle.Ptr(); }
}
// Accounts transient host strings/vectors against the same query buffer manager.
// Spillable stores remain separate; this reservation covers decoded staging.
class ScopedWorkspace {
    BufferManager &manager;
    size_t bytes;
public:
    ScopedWorkspace(BufferManager &manager,size_t bytes) : manager(manager),bytes(bytes) {
        if (bytes>256ULL*1024*1024)
            throw InvalidInputException("text_dedupe_clusters: insufficient memory for dedupe workspace");
        try { manager.ReserveMemory(bytes); }
        catch (const OutOfMemoryException &) {
            throw OutOfMemoryException("text_dedupe_clusters: insufficient memory for dedupe workspace");
        }
    }
    ScopedWorkspace(const ScopedWorkspace &)=delete;
    ScopedWorkspace &operator=(const ScopedWorkspace &)=delete;
    ~ScopedWorkspace() { manager.FreeReservedMemory(bytes); }
};
// Fixed-size ordinal state. Only the accessed block is pinned. Evicted blocks
// retain their contents in DuckDB's temp storage; no process-global spill files.
// The metadata index is explicitly reserved against the same buffer manager.
template <class T>
class ManagedArray {
    static_assert(std::is_trivially_copyable<T>::value,"managed arrays require plain values");
    BufferManager &manager;
    size_t count, per_block, metadata_bytes = 0;
    vector<shared_ptr<BlockHandle>> blocks;
public:
    ManagedArray(BufferManager &manager, size_t count, const std::function<void()> &interrupt = [] {})
        : manager(manager), count(count) {
        per_block = manager.GetBlockSize() / sizeof(T);
        if (!per_block) throw InvalidInputException("text_dedupe_clusters: insufficient memory for dedupe workspace");
        const auto nblocks = count / per_block + (count % per_block != 0);
        if (nblocks > std::numeric_limits<size_t>::max() / sizeof(shared_ptr<BlockHandle>))
            throw OutOfMemoryException("text_dedupe_clusters: ordinal index is too large");
        metadata_bytes = nblocks * sizeof(shared_ptr<BlockHandle>);
        manager.ReserveMemory(metadata_bytes);
        try {
            blocks.reserve(nblocks);
            for (size_t i=0;i<nblocks;++i) {
                interrupt();
                auto pin = manager.Allocate(MemoryTag::EXTENSION,manager.GetBlockSize(),false);
                std::memset(storage_detail::Mutable(pin,0),0,per_block*sizeof(T));
                blocks.push_back(pin.GetBlockHandle());
            }
        } catch (...) {
            manager.FreeReservedMemory(metadata_bytes);
            throw;
        }
    }
    ManagedArray(const ManagedArray &) = delete;
    ManagedArray &operator=(const ManagedArray &) = delete;
    ~ManagedArray() { manager.FreeReservedMemory(metadata_bytes); }
    size_t Size() const { return count; }
    T Get(size_t index) {
        if (index >= count) throw OutOfRangeException("text_dedupe_clusters: ordinal out of range");
        auto pin = manager.Pin(blocks[index/per_block]);
        T value;
        std::memcpy(&value,pin.Ptr()+(index%per_block)*sizeof(T),sizeof(T));
        return value;
    }
    void Set(size_t index, const T &value) {
        if (index >= count) throw OutOfRangeException("text_dedupe_clusters: ordinal out of range");
        auto pin = manager.Pin(blocks[index/per_block]);
        std::memcpy(storage_detail::Mutable(pin,0)+(index%per_block)*sizeof(T),&value,sizeof(T));
    }
};
// Append-only fixed-width pages grow without decoding nested prepared rows.
template <class T>
class ManagedAppendArray {
    BufferManager &manager;
    vector<unique_ptr<ManagedArray<T>>> pages;
    size_t count=0,metadata_bytes=0;
    static constexpr size_t PAGE_ROWS=1024;
public:
    explicit ManagedAppendArray(BufferManager &manager) : manager(manager) {}
    ~ManagedAppendArray() { manager.FreeReservedMemory(metadata_bytes); }
    size_t Size() const { return count; }
    void Append(const T &value) {
        if (count%PAGE_ROWS==0) {
            constexpr size_t overhead=128;
            manager.ReserveMemory(overhead); metadata_bytes+=overhead;
            pages.push_back(make_uniq<ManagedArray<T>>(manager,PAGE_ROWS));
        }
        pages.back()->Set(count%PAGE_ROWS,value); ++count;
    }
    T Get(size_t index) {
        if (index>=count) throw OutOfRangeException("text_dedupe_clusters: vector ordinal out of range");
        return pages[index/PAGE_ROWS]->Get(index%PAGE_ROWS);
    }
    void Set(size_t index,const T &value) {
        if (index>=count) throw OutOfRangeException("text_dedupe_clusters: vector ordinal out of range");
        pages[index/PAGE_ROWS]->Set(index%PAGE_ROWS,value);
    }
};
// Fixed-size production state shares the spillable ordinal store. Returned
// values are copies, so no reference survives a buffer pin or eviction.
struct ComponentRow {
    uint64_t parent = 0, size = 1, best_peer = 0;
    double best_score = 0;
    bool has_best = false;
    uint64_t candidates = 0, abstained = 0, vetoed = 0, below_threshold = 0, accepted = 0;
    uint64_t strict_groups_skipped = 0, retrieval_invalid_parts = 0, retrieval_too_long_parts = 0;
    uint64_t component_edges = 0;
};
class ManagedComponents {
    std::function<void()> interrupt;
    ManagedArray<ComponentRow> rows;
public:
    ManagedComponents(BufferManager &manager, size_t count, std::function<void()> interrupt = [] {})
        : interrupt(std::move(interrupt)), rows(manager,count,this->interrupt) {
        for (size_t i=0;i<count;++i) {
            if (!(i % 1024)) this->interrupt();
            ComponentRow row;
            row.parent = i;
            rows.Set(i,row);
        }
    }
    ComponentRow Get(size_t row) { return rows.Get(row); }
    void Set(size_t row, const ComponentRow &value) { rows.Set(row,value); }
    size_t Root(size_t row) {
        auto root = row;
        size_t steps = 0;
        while (rows.Get(root).parent != root) {
            if (!(steps++ % 1024)) interrupt();
            root = rows.Get(root).parent;
        }
        while (row != root) {
            if (!(steps++ % 1024)) interrupt();
            auto value = rows.Get(row);
            auto next = value.parent;
            value.parent = root;
            rows.Set(row,value);
            row = next;
        }
        return root;
    }
    void Observe(size_t row, bool abstained, bool vetoed, bool below_threshold) {
        auto value = rows.Get(row);
        ++value.candidates;
        if (abstained) ++value.abstained;
        else if (vetoed) ++value.vetoed;
        else if (below_threshold) ++value.below_threshold;
        else ++value.accepted;
        rows.Set(row,value);
    }
    void Accept(size_t a, size_t b, double score) {
        auto x = Root(a), y = Root(b);
        if (x > y) std::swap(x,y);
        auto root = rows.Get(x);
        if (x != y) {
            auto other = rows.Get(y);
            other.parent = x;
            root.size += other.size;
            root.component_edges += other.component_edges;
            rows.Set(y,other);
        }
        ++root.component_edges;
        rows.Set(x,root);
        auto update = [&](size_t row, size_t peer) {
            auto value = rows.Get(row);
            if (!value.has_best || score > value.best_score ||
                (score == value.best_score && peer < value.best_peer)) {
                value.has_best = true;
                value.best_peer = peer;
                value.best_score = score;
                rows.Set(row,value);
            }
        };
        update(a,b);
        update(b,a);
    }
};
} // namespace dedupe
} // namespace anofox
} // namespace duckdb
