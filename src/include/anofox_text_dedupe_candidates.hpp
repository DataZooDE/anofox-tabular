#pragma once
#include "anofox_text_dedupe_rows.hpp"
#include "anofox_text_dedupe_storage.hpp"
#include "anofox_text_dedupe_kernel.hpp"
#include "anofox_text_runtime.hpp"
#include "duckdb_compat.hpp"

namespace duckdb {
namespace anofox {
namespace dedupe {
// One block at a time; the relational consumer externally sorts/deduplicates
// the directed union. No process heap contains the complete candidate stream.
class BlockCandidates {
    struct OrdinalPair { uint64_t a, b; };
    unique_ptr<ManagedArray<OrdinalPair>> pairs;
    size_t count = 0;
public:
    BlockCandidates(ClientContext &context, PreparedRows &rows, size_t first, size_t size, size_t k) {
        TextInterruptScope scope(&context);
        if (!k || k>1000 || first>rows.Count() || size>rows.Count()-first)
            throw InvalidInputException("text_dedupe_clusters: invalid retrieval block");
        if (!size) return;
        size_t dimension=0;
        const auto block=rows.GetBlock(first);
        for (size_t i=0;i<size;++i) {
            TextInterruptScope::Check();
            if (rows.GetBlock(first+i)!=block)
                throw InvalidInputException("text_dedupe_clusters: retrieval block crosses block boundary");
            if (!dimension) dimension=rows.GetRetrieval(first+i).size();
        }
        if (!dimension || size<2) return;
        const auto neighbours=std::min(k,size-1);
        if (size>std::numeric_limits<size_t>::max()/neighbours)
            throw OutOfMemoryException("text_dedupe_clusters: candidate ordinal index is too large");
        auto &manager=BufferManager::GetBufferManager(context);
        pairs=make_uniq<ManagedArray<OrdinalPair>>(manager,size*neighbours,[] { TextInterruptScope::Check(); });
        // Reserve scratch separately from spillable candidates. Shrink on
        // pressure down to the minimum one-query/one-peer tile.
        const size_t minimum=ComputeKnnWorkspaceLayout(dimension,k).minimum_bytes;
        size_t scratch=std::min<size_t>(256*1024*1024,manager.GetMaxMemory()/8);
        for (;;) {
            if (scratch<minimum)
                throw InvalidInputException("text_dedupe_clusters: insufficient memory for dedupe workspace");
            try { manager.ReserveMemory(scratch); break; }
            catch (const OutOfMemoryException &) {
                if (scratch==minimum)
                    throw InvalidInputException("text_dedupe_clusters: insufficient memory for dedupe workspace");
                scratch=std::max(minimum,scratch/2);
            }
        }
        struct Reservation {
            BufferManager &manager; size_t bytes;
            ~Reservation() { manager.FreeReservedMemory(bytes); }
        } reservation {manager,scratch};
        Value thread_setting;
        duckdb_compat::TryGetContextSetting(context,"threads",thread_setting);
        const auto workers=std::min<size_t>(std::max<size_t>(1,scratch/(2*minimum)),std::min<size_t>(8,std::max<int64_t>(1,thread_setting.GetValue<int64_t>())));
        ForEachExactCandidate(size,dimension,k,scratch,
            [&](size_t row) { return rows.GetRetrieval(first+row); },
            [&](Pair pair) { pairs->Set(count++,{first+pair.first,first+pair.second}); },
            [&] { TextInterruptScope worker_scope(&context); TextInterruptScope::Check(); },workers);
    }
    size_t Count() const { return count; }
    Pair Get(size_t index) {
        if (index>=count) throw OutOfRangeException("text_dedupe_clusters: candidate ordinal out of range");
        const auto pair=pairs->Get(index);
        return {pair.a,pair.b};
    }
};
} // namespace dedupe
} // namespace anofox
} // namespace duckdb
