#pragma once

#include "anofox_text_catalogue_score.hpp"
#include "anofox_text_record_formula.hpp"
#include "anofox_text_catalogue_parallel.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace duckdb {
namespace anofox {
namespace dedupe {
using Pair = std::pair<size_t, size_t>;
using Interrupt = std::function<void()>;

struct KnnWorkspaceLayout {
    size_t vector_bytes;
    size_t query_bytes;
    size_t minimum_bytes;
};

inline KnnWorkspaceLayout ComputeKnnWorkspaceLayout(size_t dimension, size_t k) {
    using Hit = std::pair<double,size_t>;
    const size_t vector_bytes = dimension*sizeof(float)+sizeof(uint8_t);
    const size_t query_bytes = vector_bytes+(k+1)*sizeof(Hit)+sizeof(std::vector<Hit>)+k*sizeof(Pair);
    return {vector_bytes, query_bytes, query_bytes+vector_bytes};
}

// Neighbours order by {-similarity, ordinal}. Ordinals are unique within a query, so
// this is a strict total order: the k best hits do not depend on arrival order.
using KnnHit = std::pair<double,size_t>;
inline void OfferHit(std::vector<KnnHit> &heap, size_t k, const KnnHit &hit) {
    if (heap.size() == k) {
        if (!(hit < heap.front())) return;
        std::pop_heap(heap.begin(),heap.end());
        heap.pop_back();
    }
    heap.push_back(hit);
    std::push_heap(heap.begin(),heap.end());
}

// Shape of the symmetric kNN pass; tile_rows is zero when its heaps for all rows
// plus two tiles per worker do not fit the budget.
struct SymmetricKnnLayout {
    size_t tile_rows = 0;
    size_t workers = 0;
};
inline SymmetricKnnLayout ComputeSymmetricKnnLayout(size_t count, size_t dimension, size_t k, size_t total_budget,
                                                    size_t workers) {
    if (count < 2) return {};
    const size_t heap_row_bytes = (std::min(k,count-1)+1)*sizeof(KnnHit)+sizeof(std::vector<KnnHit>);
    if (count > (total_budget/2)/heap_row_bytes) return {};
    const size_t global_bytes = count*heap_row_bytes;
    if (global_bytes >= total_budget/2) return {};
    const size_t remaining = total_budget-global_bytes;
    const size_t two_rows = 2*(ComputeKnnWorkspaceLayout(dimension,k).vector_bytes+heap_row_bytes);
    workers = std::min(std::min(std::max(size_t(1),workers),size_t(8)),remaining/two_rows);
    if (!workers) return {};
    size_t tile_rows = std::min(size_t(256),remaining/workers/two_rows);
    // Leave every worker a tile of its own.
    if (workers > 1 && count >= workers) tile_rows = std::min(tile_rows,(count+workers-1)/workers);
    return {tile_rows,std::min(workers,(count+tile_rows-1)/tile_rows)};
}

// Computes each unordered pair once over the upper triangle of tiles and offers the
// similarity to both rows: CatalogueDotScore(a,b) and (b,a) are the same bits.
template <class Read, class Emit>
void ForEachSymmetricCandidate(size_t count, size_t dimension, size_t k, const SymmetricKnnLayout &layout,
                               Read read, Emit emit, const Interrupt &interrupt) {
    const auto tile_rows = layout.tile_rows;
    const auto tiles = (count+tile_rows-1)/tile_rows;
    k = std::min(k,count-1);
    struct Tile {
        size_t begin = 0, rows = 0;
        std::vector<float> vectors;
        std::vector<uint8_t> valid;
        std::vector<std::vector<KnnHit>> heaps;
    };
    std::vector<std::vector<KnnHit>> global_heaps(count);
    std::unique_ptr<std::mutex[]> tile_mutexes(new std::mutex[tiles]);
    std::atomic<size_t> next_tile {0};
    const auto load = [&](Tile &tile, size_t index) {
        interrupt();
        tile.begin = index*tile_rows;
        tile.rows = std::min(tile_rows,count-tile.begin);
        tile.vectors.resize(tile.rows*dimension);
        tile.valid.assign(tile.rows,0);
        tile.heaps.resize(tile.rows);
        for (size_t row=0;row<tile.rows;++row) {
            tile.heaps[row].clear();
            tile.heaps[row].reserve(k+1);
            const auto vec = read(tile.begin+row);
            if (vec.empty()) continue;
            if (vec.size() != dimension) throw std::invalid_argument("dedupe vector dimensions differ");
            std::copy(vec.begin(),vec.end(),tile.vectors.begin()+row*dimension);
            tile.valid[row] = 1;
        }
    };
    const auto merge = [&](const Tile &tile, size_t index) {
        std::lock_guard<std::mutex> guard(tile_mutexes[index]);
        for (size_t row=0;row<tile.rows;++row) {
            if (tile.heaps[row].empty()) continue;
            auto &heap = global_heaps[tile.begin+row];
            heap.reserve(k+1);
            for (const auto &hit : tile.heaps[row]) OfferHit(heap,k,hit);
        }
    };
    const auto score = [&](Tile &left, Tile &right) {
        const bool diagonal = &left == &right;
        for (size_t q=0;q<left.rows;++q) {
            interrupt();
            if (!left.valid[q]) continue;
            const float *vector = left.vectors.data()+q*dimension;
            for (size_t b=diagonal ? q+1 : 0;b<right.rows;++b) {
                if (!right.valid[b]) continue;
                const double distance = -CatalogueDotScore(vector,right.vectors.data()+b*dimension,dimension);
                OfferHit(left.heaps[q],k,{distance,right.begin+b});
                OfferHit(right.heaps[b],k,{distance,left.begin+q});
            }
        }
    };
    {
        catalogue::WorkPool pool(layout.workers > 1 ? layout.workers : 0);
        catalogue::ParallelMap(layout.workers,layout.workers,[&](size_t) {
            Tile row, column;
            try {
                for (size_t i; (i=next_tile.fetch_add(1))<tiles;) {
                    load(row,i); // every tile is a row tile once, so every vector is validated
                    score(row,row);
                    for (size_t j=i+1;j<tiles;++j) {
                        load(column,j);
                        score(row,column);
                        merge(column,j);
                    }
                    merge(row,i);
                }
            } catch (...) {
                next_tile = tiles; // no other worker needs to start a new tile
                throw;
            }
            return 0;
        },&pool);
    }
    for (size_t q=0;q<count;++q) {
        if (q%1024 == 0) interrupt();
        auto heap = std::move(global_heaps[q]);
        std::sort(heap.begin(),heap.end());
        for (const auto &hit : heap) emit(Pair {std::min(q,hit.second),std::max(q,hit.second)});
    }
}

// A production caller supplies spill-backed vector reads and a spillable sink.
// This emits the directed union as canonical pairs; the relational owner sorts
// and deduplicates the stream. No similarity matrix or full-block vector copy.
// Both strategies emit the identical stream: queries ascending, best hit first.
template <class Read, class Emit>
void ForEachExactCandidate(size_t count, size_t dimension, size_t k, size_t workspace_bytes,
                           Read read, Emit emit, const Interrupt &interrupt, size_t workers=1) {
    if (!count) return;
    if (!dimension || !k || k > 1000) throw std::invalid_argument("invalid dedupe kNN shape");
    const auto total_budget = std::min(workspace_bytes,size_t(256)*1024*1024);
    using Hit = KnnHit;
    const auto layout = ComputeKnnWorkspaceLayout(dimension, k);
    const size_t vector_bytes = layout.vector_bytes;
    const size_t query_bytes = layout.query_bytes;
    if (total_budget < layout.minimum_bytes)
        throw std::runtime_error("text_dedupe_clusters: insufficient memory for dedupe workspace");
    const auto symmetric = ComputeSymmetricKnnLayout(count,dimension,k,total_budget,workers);
    if (symmetric.tile_rows) {
        ForEachSymmetricCandidate(count,dimension,k,symmetric,read,emit,interrupt);
        return;
    }
    // Low-memory fallback: stream every candidate tile past a bounded query tile.
    workers = std::max(size_t(1), std::min(workers, std::min(size_t(8), total_budget / layout.minimum_bytes)));
    const auto budget = total_budget / workers;
    const auto query_rows = std::min(size_t(1024),std::max(size_t(1),(budget-vector_bytes)/(query_bytes+vector_bytes)));
    const auto candidate_rows = std::min(size_t(4096),(budget-query_rows*query_bytes)/vector_bytes);
    const auto tiles=(count+query_rows-1)/query_rows;
    catalogue::WorkPool pool(workers);
    for (size_t batch=0;batch<tiles;batch+=workers) {
      auto results=catalogue::ParallelMap(std::min(workers,tiles-batch),workers,[&](size_t worker) {
        const auto begin=(batch+worker)*query_rows;
        std::vector<Pair> output;
        interrupt();
        const auto n = std::min(query_rows,count-begin);
        std::vector<float> queries_flat(n*dimension);
        std::vector<uint8_t> query_valid(n,0);
        std::vector<std::vector<Hit>> heaps(n);
        for (size_t q=0;q<n;++q) {
            auto vec = read(begin+q);
            if (!vec.empty()) {
                if (vec.size() != dimension) throw std::invalid_argument("dedupe vector dimensions differ");
                std::copy(vec.begin(),vec.end(),queries_flat.begin()+q*dimension);
                query_valid[q] = 1;
            }
            heaps[q].reserve(k+1);
        }
        std::vector<float> candidates_flat;
        std::vector<uint8_t> candidate_valid;
        for (size_t tile=0;tile<count;tile+=candidate_rows) {
            interrupt();
            const auto peers = std::min(candidate_rows,count-tile);
            candidates_flat.resize(peers*dimension);
            candidate_valid.assign(peers,0);
            for (size_t b=0;b<peers;++b) {
                auto vec = read(tile+b);
                if (!vec.empty()) {
                    if (vec.size() != dimension) throw std::invalid_argument("dedupe vector dimensions differ");
                    std::copy(vec.begin(),vec.end(),candidates_flat.begin()+b*dimension);
                    candidate_valid[b] = 1;
                }
            }
            for (size_t q=0;q<n;++q) {
                interrupt();
                if (!query_valid[q]) continue;
                const float *q_ptr = queries_flat.data()+q*dimension;
                auto &heap = heaps[q];
                for (size_t b=0;b<peers;++b) {
                    const auto a = begin+q, peer = tile+b;
                    if (a == peer || !candidate_valid[b]) continue;
                    const double dot = CatalogueDotScore(q_ptr,candidates_flat.data()+b*dimension,dimension);
                    OfferHit(heap,k,{-dot,peer});
                }
            }
        }
        for (size_t q=0;q<n;++q) {
            std::sort(heaps[q].begin(),heaps[q].end());
            for (const auto &hit : heaps[q]) output.push_back(Pair {std::min(begin+q,hit.second),std::max(begin+q,hit.second)});
        }
        return output;
      },&pool);
      for (const auto &result : results) for (auto pair : result) emit(pair);
    }
}

// Evaluate contiguous a-runs concurrently (splitting very long single-a runs
// across workers when workers > 1); flatten in exact input order.
template <class Function>
auto ScoreOrderedRunsWithWorker(const std::vector<size_t> &keys, size_t workers, Function function,
                                catalogue::WorkPool *pool = nullptr)
    -> decltype(function(size_t(0), size_t(0), size_t(0))) {
    std::vector<Pair> runs;
    const size_t active_workers = std::max(size_t(1), workers);
    const size_t max_run = active_workers > 1
        ? std::max<size_t>(8, (keys.size() + active_workers * 2 - 1) / (active_workers * 2))
        : keys.size();
    for (size_t begin=0;begin<keys.size();) {
        size_t end=begin+1;
        while (end<keys.size() && keys[end]==keys[begin]) ++end;
        for (size_t pos=begin; pos<end; pos+=max_run) {
            runs.emplace_back(pos, std::min(end, pos+max_run));
        }
        begin=end;
    }
    auto outputs=catalogue::ParallelMapWorkers(runs.size(),active_workers,
        [&](size_t worker, size_t i) { return function(worker, runs[i].first, runs[i].second); }, pool);
    decltype(function(size_t(0), size_t(0), size_t(0))) result;
    for (auto &output : outputs) for (auto &value : output) result.push_back(std::move(value));
    return result;
}

template <class Function>
auto ScoreOrderedRuns(const std::vector<size_t> &keys,size_t workers,Function function,
                      catalogue::WorkPool *pool = nullptr)
    -> decltype(function(size_t(0),size_t(0))) {
    return ScoreOrderedRunsWithWorker(keys, workers,
        [&](size_t, size_t begin, size_t end) { return function(begin, end); }, pool);
}

using Orientation = text_match::Orientation;
struct PairScore {
    Orientation chosen;
    std::string score_orientation, veto_reason, veto_orientation;
    bool is_edge = false;
};
// The reported orientation: abstention wins over a score, then the higher score; ties go forward.
inline bool PrefersReverse(const Orientation &forward, const Orientation &reverse) {
    return forward.status == "ok" &&
        (reverse.status != "ok" || (reverse.score && forward.score && *reverse.score > *forward.score));
}
inline PairScore ScorePairFromOrientations(const Orientation &forward, const Orientation &reverse, double threshold) {
    const bool choose_reverse = PrefersReverse(forward,reverse);
    PairScore result;
    result.chosen = choose_reverse ? reverse : forward;
    result.score_orientation = choose_reverse ? "b_to_a" : "a_to_b";
    if (forward.strict_conflicts || reverse.strict_conflicts) result.veto_reason = "strict_conflict";
    if (forward.kind_conflict || reverse.kind_conflict) {
        if (!result.veto_reason.empty()) result.veto_reason += ";";
        result.veto_reason += "kind_conflict";
    }
    bool fv = forward.strict_conflicts || forward.kind_conflict;
    bool rv = reverse.strict_conflicts || reverse.kind_conflict;
    if (fv || rv) result.veto_orientation = fv && rv ? "both" : fv ? "a_to_b" : "b_to_a";
    result.is_edge = forward.status == "ok" && reverse.status == "ok" && result.chosen.score &&
        std::isfinite(*result.chosen.score) && *result.chosen.score >= threshold && result.veto_reason.empty();
    return result;
}
template <class Scorer>
PairScore ScorePair(size_t a, size_t b, double threshold, Scorer scorer) {
    const auto forward = scorer(a,b), reverse = scorer(b,a);
    return ScorePairFromOrientations(forward,reverse,threshold);
}
} // namespace dedupe

namespace text_match {
// Returns the caller's stored embedding of a prepared field. The reference must stay
// valid during the call; a callable that returns by value would leave it dangling.
using RecordEmbeddingRefProvider = std::function<const RecordEmbedding &(const PreparedRecordField &)>;
struct RecordPairEvaluation {
    Orientation forward;
    Orientation reverse;
    // PreparedRecordScore::values of the orientation PrefersReverse selects;
    // empty unless diagnostics were requested.
    vector<Value> chosen_values;
};
// Scores a record pair in both directions at once. The orientations are bit-identical
// to RecordFormulaEvaluator::ScoreRecord(a,b) and (b,a), but symmetric work is shared
// and no DuckDB Value is built unless diagnostics are requested. Use one per worker.
class RecordPairEvaluator {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    explicit RecordPairEvaluator(ClientContext &context);
    ~RecordPairEvaluator();
    void WarmUp();
    RecordPairEvaluation ScorePairRecords(const vector<PreparedRecordField> &a, const vector<PreparedRecordField> &b,
                                          const vector<RecordFieldPlan> &plan, bool truncate,
                                          const RecordEmbeddingRefProvider &provider, bool build_diagnostics);
};
} // namespace text_match
} // namespace anofox
} // namespace duckdb
