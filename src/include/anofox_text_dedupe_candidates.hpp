#pragma once
#include "anofox_text_dedupe_rows.hpp"
#include "anofox_text_dedupe_storage.hpp"
#include "anofox_text_dedupe_kernel.hpp"
#include "anofox_text_runtime.hpp"
#include "anofox_sql_utils.hpp"
#include "anofox_trace.hpp"
#include "duckdb_compat.hpp"
#include "duckdb/function/cast/variant/array_to_variant.hpp"
#include "duckdb/main/appender.hpp"
#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>
#include <type_traits>
#include <vector>

namespace duckdb {
namespace anofox {
namespace dedupe {

enum class RetrievalBackend { Auto, Exact, DuckIR, Vss };
constexpr size_t ANN_BLOCK_THRESHOLD = 2048;
constexpr bool IS_DUCKDB_2_OR_LATER =
    duckdb_compat::EntryLookupTakesQualifiedName::value &&
    !std::is_convertible_v<std::string, duckdb_compat::IdentifierType>;

inline RetrievalBackend ParseRetrievalBackend(const std::string &value) {
    if (value == "auto") return RetrievalBackend::Auto;
    if (value == "exact") return RetrievalBackend::Exact;
    if (value == "duckir") return RetrievalBackend::DuckIR;
    if (value == "vss") return RetrievalBackend::Vss;
    throw BinderException("text_dedupe_clusters: retrieval " + value + " must be 'auto', 'exact', 'duckir' or 'vss'");
}

namespace candidate_detail {
template <class AV = ArrayVector>
auto ArrayChildMutable(Vector &v, int) -> decltype(AV::GetChildMutable(v)) {
    return AV::GetChildMutable(v);
}
template <class AV = ArrayVector>
auto ArrayChildMutable(Vector &v, long) -> decltype(AV::GetEntry(v)) {
    return AV::GetEntry(v);
}
} // namespace candidate_detail

// One block at a time; the relational consumer externally sorts/deduplicates
// the directed union. No process heap contains the complete candidate stream.
class BlockCandidates {
    struct OrdinalPair { uint64_t a, b; };
    unique_ptr<ManagedArray<OrdinalPair>> pairs;
    size_t count = 0;

    static bool TryLoadLocalExtension(ClientContext &context, Connection &sibling, const char *ext_name) {
        ThrowIfInterrupted(context);
        auto probe = sibling.Query(
            "SELECT installed, loaded FROM duckdb_extensions() WHERE extension_name = '" +
            std::string(ext_name) + "'");
        ThrowIfInterrupted(context);
        if (!probe || probe->HasError()) return false;
        auto chunk = probe->Fetch();
        if (!chunk || chunk->size() == 0) return false;
        const auto installed_val = chunk->GetValue(0, 0);
        const auto loaded_val = chunk->GetValue(1, 0);
        const bool installed = !installed_val.IsNull() && installed_val.GetValue<bool>();
        const bool loaded = !loaded_val.IsNull() && loaded_val.GetValue<bool>();
        if (loaded) return true;
        if (!installed) return false;
        auto load_res = sibling.Query("LOAD " + std::string(ext_name));
        ThrowIfInterrupted(context);
        if (!load_res || load_res->HasError()) return false;
        return true;
    }

    // Kernel scratch, reserved separately from the spillable candidates. Shrinks on
    // pressure down to the minimum one-query/one-peer tile.
    struct KernelScratch {
        BufferManager &manager;
        const size_t minimum;
        size_t bytes;
        KernelScratch(BufferManager &manager, size_t dimension, size_t k)
            : manager(manager), minimum(ComputeKnnWorkspaceLayout(dimension, k).minimum_bytes),
              bytes((std::min)(size_t(256) * 1024 * 1024, static_cast<size_t>(manager.GetMaxMemory() / 8))) {
            for (;;) {
                if (bytes < minimum)
                    throw InvalidInputException("text_dedupe_clusters: insufficient memory for dedupe workspace");
                try { manager.ReserveMemory(bytes); break; }
                catch (const OutOfMemoryException &) {
                    if (bytes == minimum)
                        throw InvalidInputException("text_dedupe_clusters: insufficient memory for dedupe workspace");
                    bytes = (std::max)(minimum, bytes / 2);
                }
            }
        }
        KernelScratch(const KernelScratch &) = delete;
        KernelScratch &operator=(const KernelScratch &) = delete;
        ~KernelScratch() { manager.FreeReservedMemory(bytes); }
        size_t Workers(ClientContext &context) const {
            Value threads;
            duckdb_compat::TryGetContextSetting(context, "threads", threads);
            const auto limit = (std::min)(static_cast<size_t>(TextMaxWorkers(&context)),
                                          static_cast<size_t>((std::max)(int64_t(1), threads.GetValue<int64_t>())));
            return (std::min)((std::max)(size_t(1), bytes / (2 * minimum)), limit);
        }
    };

    void AllocatePairs(ClientContext &context, size_t size, size_t k) {
        const auto neighbours = (std::min)(k, size - 1);
        if (size > (std::numeric_limits<size_t>::max)() / neighbours)
            throw OutOfMemoryException("text_dedupe_clusters: candidate ordinal index is too large");
        pairs = make_uniq<ManagedArray<OrdinalPair>>(BufferManager::GetBufferManager(context), size * neighbours,
                                                     [] { TextInterruptScope::Check(); });
        count = 0;
    }

    void RunExactCandidates(ClientContext &context, PreparedRows &rows, size_t first, size_t size,
                            size_t dimension, size_t k) {
        AnofoxTrace(AnofoxLogLevel::Debug, "text_dedupe: retrieval_backend=exact block_size=" + std::to_string(size));
        AllocatePairs(context, size, k);
        const KernelScratch scratch(BufferManager::GetBufferManager(context), dimension, k);
        ForEachExactCandidate(size, dimension, k, scratch.bytes,
            [&](size_t row) { return rows.GetRetrieval(first + row); },
            [&](Pair pair) { pairs->Set(count++, {first + pair.first, first + pair.second}); },
            [&] { TextInterruptScope worker_scope(&context); TextInterruptScope::Check(); }, scratch.Workers(context));
    }

    // False, leaving no candidates, if the kernel declines the block (see ForEachBuiltinAnnCandidate).
    bool RunBuiltinAnnCandidates(ClientContext &context, PreparedRows &rows, size_t first, size_t size,
                                 size_t dimension, size_t k) {
        AllocatePairs(context, size, k);
        const KernelScratch scratch(BufferManager::GetBufferManager(context), dimension, k);
        const bool completed = ForEachBuiltinAnnCandidate(size, dimension, k, scratch.bytes,
            [&](size_t row) { return rows.GetRetrieval(first + row); },
            [&](Pair pair) { pairs->Set(count++, {first + pair.first, first + pair.second}); },
            [&] { TextInterruptScope worker_scope(&context); TextInterruptScope::Check(); }, scratch.Workers(context));
        if (!completed) {
            pairs.reset();
            count = 0;
        }
        return completed;
    }

    bool RunIndexJoinCandidates(ClientContext &context, PreparedRows &rows, size_t first, size_t size,
                                size_t dimension, size_t k, RetrievalBackend backend, bool explicit_backend) {
        const char *ext_name = (backend == RetrievalBackend::DuckIR) ? "duckir" : "vss";
        const char *index_type = (backend == RetrievalBackend::DuckIR) ? "DUCKIR_VSS" : "HNSW";
        auto sibling = OpenSiblingConnection(context);
        SiblingInterruptForwarder forwarder(context, sibling);
        try {
            if (!TryLoadLocalExtension(context, sibling, ext_name)) {
                if (explicit_backend) {
                    throw InvalidInputException(std::string("text_dedupe_clusters: retrieval '") + ext_name +
                        "' requires the " + ext_name + " extension to be installed locally");
                }
                AnofoxTrace(AnofoxLogLevel::Debug, std::string("text_dedupe: ann_unavailable backend=") + ext_name);
                return false;
            }
            size_t valid_rows = 0;
            std::vector<float> first_vec;
            bool all_identical = true;
            for (size_t row = 0; row < size; ++row) {
                if (!(row % 256)) {
                    TextInterruptScope::Check();
                    ThrowIfInterrupted(context);
                }
                const auto vec = rows.GetRetrieval(first + row);
                if (vec.empty()) continue;
                if (vec.size() != dimension)
                    throw InvalidInputException("text_dedupe_clusters: dedupe vector dimensions differ");
                if (valid_rows == 0) {
                    first_vec = vec;
                } else if (all_identical && vec != first_vec) {
                    all_identical = false;
                }
                ++valid_rows;
            }
            if (valid_rows < 2) {
                AnofoxTrace(AnofoxLogLevel::Debug, std::string("text_dedupe: retrieval_backend=") + ext_name +
                            " block_size=" + std::to_string(size) + " valid_rows=" + std::to_string(valid_rows));
                return true;
            }
            if (backend == RetrievalBackend::DuckIR && all_identical) {
                if (!explicit_backend) {
                    AnofoxTrace(AnofoxLogLevel::Debug, "text_dedupe: ann_skipped backend=duckir reason=identical_vectors");
                    return false;
                }
                throw InvalidInputException(
                    "text_dedupe_clusters: retrieval 'duckir' cannot index a block where all vectors are identical; use 'auto', 'vss', or 'exact'");
            }
            auto create_res = sibling.Query(
                "CREATE TEMP TABLE __anofox_dedupe_vecs (oid UBIGINT, v FLOAT[" + std::to_string(dimension) + "])");
            ThrowIfInterrupted(context);
            if (!create_res || create_res->HasError()) {
                const std::string err = create_res ? create_res->GetError() : "unknown error";
                if (explicit_backend) {
                    throw InvalidInputException(std::string("text_dedupe_clusters: retrieval '") + ext_name +
                        "' failed to create temp table: " + err);
                }
                AnofoxTrace(AnofoxLogLevel::Debug, std::string("text_dedupe: ann_temp_table_failed backend=") +
                            ext_name + " error=" + err);
                return false;
            }
            {
                Appender appender(sibling, duckdb_compat::Ident("temp"), duckdb_compat::Ident("main"),
                                  duckdb_compat::Ident("__anofox_dedupe_vecs"));
                vector<LogicalType> chunk_types {
                    LogicalTypeId::UBIGINT,
                    LogicalType::ARRAY(LogicalTypeId::FLOAT, dimension)
                };
                DataChunk chunk;
                chunk.Initialize(context, chunk_types);
                idx_t batch_rows = 0;
                auto flush_batch = [&]() {
                    if (!batch_rows) return;
                    duckdb_compat::SetChildCardinality(chunk, batch_rows);
                    auto &arr_child = candidate_detail::ArrayChildMutable(chunk.data[1], 0);
                    duckdb_compat::SetVectorSize(arr_child, batch_rows * dimension);
                    appender.AppendDataChunk(chunk);
                    chunk.Reset();
                    batch_rows = 0;
                };
                for (size_t row = 0; row < size; ++row) {
                    if (!(row % 256)) {
                        TextInterruptScope::Check();
                        ThrowIfInterrupted(context);
                    }
                    const auto vec = rows.GetRetrieval(first + row);
                    if (vec.empty()) continue;
                    auto *oid_data = duckdb_compat::FlatData<uint64_t>(chunk.data[0]);
                    auto &arr_child = candidate_detail::ArrayChildMutable(chunk.data[1], 0);
                    auto *float_data = duckdb_compat::FlatData<float>(arr_child);
                    oid_data[batch_rows] = static_cast<uint64_t>(first + row);
                    std::copy(vec.begin(), vec.end(), float_data + batch_rows * dimension);
                    ++batch_rows;
                    if (batch_rows == STANDARD_VECTOR_SIZE) {
                        flush_batch();
                    }
                }
                flush_batch();
                appender.Close();
            }
            ThrowIfInterrupted(context);
            const std::string index_sql =
                std::string("CREATE INDEX __anofox_dedupe_idx ON temp.main.__anofox_dedupe_vecs USING ") +
                index_type + " (v) WITH (metric = 'cosine')";
            auto index_res = sibling.Query(index_sql);
            ThrowIfInterrupted(context);
            if (!index_res || index_res->HasError()) {
                const std::string err = index_res ? index_res->GetError() : "unknown error";
                if (explicit_backend) {
                    throw InvalidInputException(std::string("text_dedupe_clusters: retrieval '") + ext_name +
                        "' index build failed: " + err);
                }
                AnofoxTrace(AnofoxLogLevel::Debug, std::string("text_dedupe: ann_index_failed backend=") +
                            ext_name + " error=" + err);
                return false;
            }
            const size_t per_row = std::min(k + 1, size - 1);
            if (size > std::numeric_limits<size_t>::max() / per_row)
                throw OutOfMemoryException("text_dedupe_clusters: candidate ordinal index is too large");
            const size_t capacity = size * per_row;
            auto &manager = BufferManager::GetBufferManager(context);
            pairs = make_uniq<ManagedArray<OrdinalPair>>(manager, capacity, [] { TextInterruptScope::Check(); });
            count = 0;

            const std::string lateral_sql =
                "SELECT q.oid, n.oid "
                "FROM temp.main.__anofox_dedupe_vecs q, "
                "LATERAL (SELECT oid FROM temp.main.__anofox_dedupe_vecs "
                "ORDER BY array_cosine_distance(v, q.v) LIMIT " + std::to_string(k + 1) + ") n "
                "WHERE q.oid != n.oid";
            auto stream = StreamQuery(sibling, lateral_sql);
            ThrowIfInterrupted(context);
            if (!stream || stream->HasError()) {
                const std::string err = stream ? stream->GetError() : "unknown error";
                pairs.reset();
                count = 0;
                if (explicit_backend) {
                    throw InvalidInputException(std::string("text_dedupe_clusters: retrieval '") + ext_name +
                        "' query failed: " + err);
                }
                AnofoxTrace(AnofoxLogLevel::Debug, std::string("text_dedupe: ann_query_failed backend=") +
                            ext_name + " error=" + err);
                return false;
            }
            while (auto chunk = stream->Fetch()) {
                TextInterruptScope::Check();
                ThrowIfInterrupted(context);
                if (chunk->size() == 0) break;
                UnifiedVectorFormat q_fmt, n_fmt;
                duckdb_compat::ToUnifiedFormat(chunk->data[0], chunk->size(), q_fmt);
                duckdb_compat::ToUnifiedFormat(chunk->data[1], chunk->size(), n_fmt);
                const auto *q_data = UnifiedVectorFormat::GetData<uint64_t>(q_fmt);
                const auto *n_data = UnifiedVectorFormat::GetData<uint64_t>(n_fmt);
                for (idx_t r = 0; r < chunk->size(); ++r) {
                    const auto qi = q_fmt.sel->get_index(r);
                    const auto ni = n_fmt.sel->get_index(r);
                    if (!q_fmt.validity.RowIsValid(qi) || !n_fmt.validity.RowIsValid(ni))
                        throw InternalException("text_dedupe_clusters: NULL oid in ANN candidate stream");
                    const auto q_oid = q_data[qi];
                    const auto n_oid = n_data[ni];
                    if (count >= capacity)
                        throw InternalException("text_dedupe_clusters: ANN candidate capacity exceeded");
                    pairs->Set(count++, {std::min(q_oid, n_oid), std::max(q_oid, n_oid)});
                }
            }
            ThrowIfInterrupted(context);
            if (stream->HasError()) {
                const std::string err = stream->GetError();
                pairs.reset();
                count = 0;
                if (explicit_backend) {
                    throw InvalidInputException(std::string("text_dedupe_clusters: retrieval '") + ext_name +
                        "' stream failed: " + err);
                }
                AnofoxTrace(AnofoxLogLevel::Debug, std::string("text_dedupe: ann_stream_failed backend=") +
                            ext_name + " error=" + err);
                return false;
            }
            AnofoxTrace(AnofoxLogLevel::Debug, std::string("text_dedupe: retrieval_backend=") + ext_name +
                        " block_size=" + std::to_string(size) + " pairs=" + std::to_string(count));
            return true;
        } catch (const InterruptException &) {
            pairs.reset();
            count = 0;
            throw;
        } catch (const InvalidInputException &) {
            ThrowIfInterrupted(context);
            pairs.reset();
            count = 0;
            throw;
        } catch (const OutOfMemoryException &) {
            ThrowIfInterrupted(context);
            pairs.reset();
            count = 0;
            throw;
        } catch (const InternalException &) {
            ThrowIfInterrupted(context);
            pairs.reset();
            count = 0;
            throw;
        } catch (const std::exception &ex) {
            ThrowIfInterrupted(context);
            pairs.reset();
            count = 0;
            if (explicit_backend) {
                throw InvalidInputException(std::string("text_dedupe_clusters: retrieval '") + ext_name +
                    "' failed: " + ex.what());
            }
            AnofoxTrace(AnofoxLogLevel::Debug, std::string("text_dedupe: ann_exception backend=") +
                        ext_name + " error=" + ex.what());
            return false;
        }
    }

public:
    BlockCandidates(ClientContext &context, PreparedRows &rows, size_t first, size_t size, size_t k,
                    RetrievalBackend backend = RetrievalBackend::Auto) {
        TextInterruptScope scope(&context);
        if (!k || k > 1000 || first > rows.Count() || size > rows.Count() - first)
            throw InvalidInputException("text_dedupe_clusters: invalid retrieval block");
        if (!size) return;
        size_t dimension = 0;
        const auto block = rows.GetBlock(first);
        for (size_t i = 0; i < size; ++i) {
            TextInterruptScope::Check();
            if (rows.GetBlock(first + i) != block)
                throw InvalidInputException("text_dedupe_clusters: retrieval block crosses block boundary");
            if (!dimension) dimension = rows.GetRetrieval(first + i).size();
        }
        if (!dimension || size < 2) return;

        if (backend == RetrievalBackend::Exact) {
            RunExactCandidates(context, rows, first, size, dimension, k);
            return;
        }
        if (backend == RetrievalBackend::DuckIR) {
            if constexpr (!IS_DUCKDB_2_OR_LATER) {
                throw BinderException("text_dedupe_clusters: retrieval 'duckir' requires DuckDB 2.0+");
            } else {
                RunIndexJoinCandidates(context, rows, first, size, dimension, k, RetrievalBackend::DuckIR, true);
            }
            return;
        }
        if (backend == RetrievalBackend::Vss) {
            if constexpr (!IS_DUCKDB_2_OR_LATER) {
                throw BinderException("text_dedupe_clusters: retrieval 'vss' requires DuckDB 2.0+");
            } else {
                RunIndexJoinCandidates(context, rows, first, size, dimension, k, RetrievalBackend::Vss, true);
            }
            return;
        }
        // RetrievalBackend::Auto
        if constexpr (IS_DUCKDB_2_OR_LATER) {
            if (size > ANN_BLOCK_THRESHOLD) {
                if (RunIndexJoinCandidates(context, rows, first, size, dimension, k, RetrievalBackend::DuckIR, false)) {
                    return;
                }
                if (RunIndexJoinCandidates(context, rows, first, size, dimension, k, RetrievalBackend::Vss, false)) {
                    return;
                }
            }
        }
        if (size > ANN_BLOCK_THRESHOLD) {
            AnofoxTrace(AnofoxLogLevel::Warn,
                        "text_dedupe: retrieval='auto' has no ANN extension for a large block (block_size=" +
                        std::to_string(size) + ") and uses the built-in approximate prefilter, or exact O(N^2) kNN "
                        "if the block is degenerate or memory is tight. Split it with block_by" +
                        (IS_DUCKDB_2_OR_LATER ? ", or install the duckir or vss extension for indexed retrieval."
                                              : "; indexed retrieval (duckir, vss) needs DuckDB 2.0 or later."));
            if (RunBuiltinAnnCandidates(context, rows, first, size, dimension, k)) {
                AnofoxTrace(AnofoxLogLevel::Debug,
                            "text_dedupe: retrieval_backend=builtin_ann block_size=" + std::to_string(size));
                return;
            }
            AnofoxTrace(AnofoxLogLevel::Debug, "text_dedupe: ann_skipped backend=builtin_ann reason=degenerate_or_memory");
        }
        RunExactCandidates(context, rows, first, size, dimension, k);
    }
    size_t Count() const { return count; }
    Pair Get(size_t index) {
        if (index >= count) throw OutOfRangeException("text_dedupe_clusters: candidate ordinal out of range");
        const auto pair = pairs->Get(index);
        return {pair.a, pair.b};
    }
};
} // namespace dedupe
} // namespace anofox
} // namespace duckdb
