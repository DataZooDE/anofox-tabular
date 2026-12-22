#pragma once

#include "anofox_text_catalogue_score.hpp"
#include "anofox_text_record_formula.hpp"
#include "anofox_text_catalogue_parallel.hpp"
#include "anofox_text_runtime.hpp"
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

// The error bound of CatalogueDotPrefilter needs vectors of about unit length at most.
inline bool WithinUnitNorm(const float *vector, size_t dimension) {
    float norm_sq = 0;
    for (size_t d=0;d<dimension;++d) norm_sq += vector[d]*vector[d];
    return std::isfinite(norm_sq) && norm_sq <= 1.02F;
}
// True only if CatalogueDotScore(a,b) is certainly below the similarity `cutoff` of the
// worst kept hit. Scores are clamped at -1, so nothing is below a cutoff of -1: such a
// pair can still win the tie by its ordinal. Requires WithinUnitNorm for both vectors.
inline bool ScoresBelow(const float *a, const float *b, size_t dimension, double cutoff) {
    return cutoff > -1.0 && CatalogueDotPrefilterRejects(a,b,dimension,cutoff);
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
    workers = (std::min)((std::min)((std::max)(size_t(1),workers),size_t(MAX_TEXT_MAX_WORKERS)),remaining/two_rows);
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
        bool unit = true; // every valid vector is within unit norm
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
        tile.unit = true;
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
            tile.unit = tile.unit && WithinUnitNorm(vec.data(),dimension);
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
        const bool prefilter = dimension <= CATALOGUE_DOT_PREFILTER_MAX_DIM && left.unit && right.unit;
        for (size_t q=0;q<left.rows;++q) {
            interrupt();
            if (!left.valid[q]) continue;
            const float *vector = left.vectors.data()+q*dimension;
            for (size_t b=diagonal ? q+1 : 0;b<right.rows;++b) {
                if (!right.valid[b]) continue;
                const float *peer = right.vectors.data()+b*dimension;
                // Skip only pairs that neither of the two full heaps can take.
                if (prefilter && left.heaps[q].size() == k && right.heaps[b].size() == k &&
                    ScoresBelow(vector,peer,dimension,(std::min)(-left.heaps[q].front().first,-right.heaps[b].front().first)))
                    continue;
                const double distance = -CatalogueDotScore(vector,peer,dimension);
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
    workers = (std::max)(size_t(1), (std::min)(workers, (std::min)(size_t(MAX_TEXT_MAX_WORKERS), total_budget / layout.minimum_bytes)));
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
        bool query_unit = true;
        std::vector<std::vector<Hit>> heaps(n);
        for (size_t q=0;q<n;++q) {
            auto vec = read(begin+q);
            if (!vec.empty()) {
                if (vec.size() != dimension) throw std::invalid_argument("dedupe vector dimensions differ");
                std::copy(vec.begin(),vec.end(),queries_flat.begin()+q*dimension);
                query_valid[q] = 1;
                query_unit = query_unit && WithinUnitNorm(vec.data(),dimension);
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
            bool candidate_unit = true;
            for (size_t b=0;b<peers;++b) {
                auto vec = read(tile+b);
                if (!vec.empty()) {
                    if (vec.size() != dimension) throw std::invalid_argument("dedupe vector dimensions differ");
                    std::copy(vec.begin(),vec.end(),candidates_flat.begin()+b*dimension);
                    candidate_valid[b] = 1;
                    candidate_unit = candidate_unit && WithinUnitNorm(vec.data(),dimension);
                }
            }
            const bool prefilter = dimension <= CATALOGUE_DOT_PREFILTER_MAX_DIM && query_unit && candidate_unit;
            for (size_t q=0;q<n;++q) {
                interrupt();
                if (!query_valid[q]) continue;
                const float *q_ptr = queries_flat.data()+q*dimension;
                auto &heap = heaps[q];
                for (size_t b=0;b<peers;++b) {
                    const auto a = begin+q, peer = tile+b;
                    if (a == peer || !candidate_valid[b]) continue;
                    const float *c_ptr = candidates_flat.data()+b*dimension;
                    if (prefilter && heap.size() == k && ScoresBelow(q_ptr,c_ptr,dimension,-heap.front().first)) continue;
                    const double dot = CatalogueDotScore(q_ptr,c_ptr,dimension);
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

// Built-in approximate kNN: an inverted file (IVF) over spherical k-means centroids. It
// only selects which peers are scored; every emitted similarity is CatalogueDotScore.
// Sampling, seeding, training and tie breaks use neither random numbers nor hashes, and
// parallel steps write to fixed positions, so the output does not depend on the workers.
namespace ann_detail {
constexpr size_t SAMPLE_CAP = 4096;
constexpr size_t MIN_LISTS = 16;
constexpr size_t MAX_LISTS = 256;
constexpr int KMEANS_ITERATIONS = 3;

inline size_t TargetLists(size_t rows) {
    const auto root = static_cast<size_t>(std::sqrt(static_cast<double>(rows)));
    return (std::max)(size_t(MIN_LISTS),(std::min)(size_t(MAX_LISTS),root));
}
// Appends the vector scaled to unit length; false for a zero or nonfinite vector.
template <class Component>
bool AppendNormalized(std::vector<float> &target, const Component *vector, size_t dimension) {
    double norm_sq = 0;
    for (size_t d=0;d<dimension;++d) norm_sq += static_cast<double>(vector[d])*static_cast<double>(vector[d]);
    const auto norm = std::sqrt(norm_sq);
    if (!std::isfinite(norm) || !(norm > 0)) return false;
    for (size_t d=0;d<dimension;++d) target.push_back(static_cast<float>(static_cast<double>(vector[d])/norm));
    return true;
}
// The most similar centroid of each row, the first one on ties. vector_of(row, buffer)
// returns the row's floats and may use the buffer of the calling worker.
template <class VectorOf>
std::vector<uint32_t> AssignNearest(size_t rows, size_t dimension, const std::vector<float> &centroids,
                                    VectorOf vector_of, size_t workers, catalogue::WorkPool &pool,
                                    const Interrupt &interrupt) {
    constexpr size_t CHUNK_ROWS = 256;
    const auto lists = centroids.size()/dimension;
    std::vector<uint32_t> nearest(rows,0);
    catalogue::ParallelMap((rows+CHUNK_ROWS-1)/CHUNK_ROWS,workers,[&](size_t chunk) {
        interrupt();
        std::vector<float> buffer;
        const auto begin = chunk*CHUNK_ROWS, end = (std::min)(rows,begin+CHUNK_ROWS);
        for (size_t row=begin;row<end;++row) {
            const float *vector = vector_of(row,buffer);
            double best = CatalogueDotScore(vector,centroids.data(),dimension);
            for (size_t list=1;list<lists;++list) {
                const auto similarity = CatalogueDotScore(vector,centroids.data()+list*dimension,dimension);
                if (similarity > best) {
                    best = similarity;
                    nearest[row] = static_cast<uint32_t>(list);
                }
            }
        }
        return 0;
    },&pool);
    return nearest;
}
// Furthest-point (max-min cosine) seeding: each step takes the sampled vector that the
// chosen centroids cover worst. Stops early when every sampled vector is covered.
inline std::vector<float> SeedCentroids(const std::vector<float> &sample, size_t dimension, size_t target,
                                        const Interrupt &interrupt) {
    const auto rows = sample.size()/dimension;
    std::vector<float> centroids;
    centroids.reserve(target*dimension);
    std::vector<double> best(rows,-2.0);
    for (size_t pick=0;;) {
        interrupt();
        const float *centroid = sample.data()+pick*dimension;
        centroids.insert(centroids.end(),centroid,centroid+dimension);
        if (centroids.size() >= target*dimension) break;
        size_t worst = 0;
        for (size_t row=0;row<rows;++row) {
            best[row] = (std::max)(best[row],CatalogueDotScore(sample.data()+row*dimension,centroid,dimension));
            if (best[row] < best[worst]) worst = row;
        }
        if (best[worst] >= 1.0-1e-6) break;
        pick = worst;
    }
    return centroids;
}
// Spherical k-means on the unit-length sample. Lists that become empty are dropped.
inline std::vector<float> TrainCentroids(const std::vector<float> &sample, size_t dimension, size_t target,
                                         size_t workers, catalogue::WorkPool &pool, const Interrupt &interrupt) {
    const auto rows = sample.size()/dimension;
    auto centroids = SeedCentroids(sample,dimension,target,interrupt);
    for (int iteration=0;iteration<KMEANS_ITERATIONS;++iteration) {
        const auto lists = centroids.size()/dimension;
        if (lists < 2 || lists >= rows) break;
        const auto nearest = AssignNearest(rows,dimension,centroids,
            [&](size_t row, std::vector<float> &) { return sample.data()+row*dimension; },workers,pool,interrupt);
        std::vector<double> sums(centroids.size(),0.0);
        for (size_t row=0;row<rows;++row)
            for (size_t d=0;d<dimension;++d)
                sums[nearest[row]*dimension+d] += static_cast<double>(sample[row*dimension+d]);
        centroids.clear();
        for (size_t list=0;list<lists;++list) AppendNormalized(centroids,sums.data()+list*dimension,dimension);
    }
    return centroids;
}
} // namespace ann_detail

// Approximate counterpart of ForEachExactCandidate with the same stream order: queries
// ascending, best hit first. Returns false, before anything was emitted, if the vectors
// offer no partition worth probing or the workspace is too small; the caller then runs
// the exact kernel.
template <class Read, class Emit>
bool ForEachBuiltinAnnCandidate(size_t count, size_t dimension, size_t k, size_t workspace_bytes,
                                Read read, Emit emit, const Interrupt &interrupt, size_t workers = 1) {
    if (count < 2) return true;
    if (!dimension || !k || k > 1000) throw std::invalid_argument("invalid dedupe kNN shape");
    k = (std::min)(k,count-1);
    workers = (std::min)(size_t(MAX_TEXT_MAX_WORKERS),(std::max)(size_t(1),workers));
    // Half of the budget may hold all vectors, a quarter the row index and the centroids,
    // and a quarter first the training sample and then the query workers.
    const auto total_budget = (std::min)(workspace_bytes,size_t(256)*1024*1024);
    const auto quarter = total_budget/4;
    const auto row_bytes = dimension*sizeof(float);
    const size_t index_row_bytes = 2*sizeof(size_t)+sizeof(uint32_t);
    const auto centroid_bytes = ann_detail::TargetLists(count)*dimension*(sizeof(float)+sizeof(double));
    if (centroid_bytes > quarter || count > (quarter-centroid_bytes)/index_row_bytes) return false;

    std::vector<size_t> valid_rows; // ascending ordinals of the rows that have a vector
    valid_rows.reserve(count);
    std::vector<float> flat_vectors;
    const auto flat_capacity = total_budget/2/row_bytes;
    flat_vectors.reserve((std::min)(count,flat_capacity)*dimension);
    bool flat = true, all_unit = true, all_identical = true;
    {
        std::vector<float> first_vector;
        for (size_t row=0;row<count;++row) {
            if (row%256 == 0) interrupt();
            auto vector = read(row);
            if (vector.empty()) continue;
            if (vector.size() != dimension) throw std::invalid_argument("dedupe vector dimensions differ");
            all_unit = all_unit && WithinUnitNorm(vector.data(),dimension);
            if (flat && valid_rows.size() == flat_capacity) {
                flat = false;
                std::vector<float>().swap(flat_vectors);
            }
            if (flat) flat_vectors.insert(flat_vectors.end(),vector.begin(),vector.end());
            if (valid_rows.empty()) first_vector = std::move(vector);
            else all_identical = all_identical && vector == first_vector;
            valid_rows.push_back(row);
        }
    }
    const auto valid = valid_rows.size();
    if (valid < 2) return true;
    if (all_identical) return false;
    // Rows are addressed by their position in valid_rows from here on.
    const auto vector_of = [&](size_t row, std::vector<float> &buffer) -> const float * {
        if (flat) return flat_vectors.data()+row*dimension;
        buffer = read(valid_rows[row]);
        return buffer.data();
    };

    catalogue::WorkPool pool(workers > 1 ? workers : 0);
    const auto target_lists = ann_detail::TargetLists(valid);
    std::vector<float> centroids;
    {
        const auto sample_rows = (std::min)((std::min)(size_t(ann_detail::SAMPLE_CAP),valid),quarter/row_bytes);
        if (sample_rows < (std::min)(valid,2*target_lists)) return false;
        std::vector<float> sample, buffer;
        sample.reserve(sample_rows*dimension);
        for (size_t s=0;s<sample_rows;++s) {
            if (s%256 == 0) interrupt();
            ann_detail::AppendNormalized(sample,vector_of(s*valid/sample_rows,buffer),dimension);
        }
        const auto usable = sample.size()/dimension;
        if (usable < 2) return false;
        centroids = ann_detail::TrainCentroids(sample,dimension,(std::min)(usable,target_lists),workers,pool,interrupt);
    }
    const auto lists = centroids.size()/dimension;
    if (lists < 2) return false;

    // Inverted lists in CSR form; the rows of a bucket stay ascending.
    const auto row_bucket = ann_detail::AssignNearest(valid,dimension,centroids,vector_of,workers,pool,interrupt);
    std::vector<size_t> bucket_offsets(lists+1,0), bucket_rows(valid);
    for (const auto bucket : row_bucket) ++bucket_offsets[bucket+1];
    if (*std::max_element(bucket_offsets.begin(),bucket_offsets.end()) > valid*3/4) return false; // nothing to prune
    std::partial_sum(bucket_offsets.begin(),bucket_offsets.end(),bucket_offsets.begin());
    {
        auto next = bucket_offsets;
        for (size_t row=0;row<valid;++row) bucket_rows[next[row_bucket[row]]++] = row;
    }

    using Probe = std::pair<uint32_t,uint32_t>; // bucket, query within the tile
    using RankedList = std::pair<double,uint32_t>;
    const auto worker_bytes = lists*sizeof(RankedList);
    const auto query_bytes = ComputeKnnWorkspaceLayout(dimension,k).query_bytes+lists*sizeof(Probe);
    const auto minimum_worker_bytes = worker_bytes+query_bytes+row_bytes;
    if (quarter < minimum_worker_bytes) return false;
    workers = (std::min)(workers,quarter/minimum_worker_bytes);
    const auto tile_budget = quarter/workers-worker_bytes;
    // Without the flat copy a larger query tile shares each peer that has to be read.
    const auto query_rows = flat
        ? (std::max)(size_t(1),(std::min)((std::min)(size_t(256),(valid+4*workers-1)/(4*workers)),tile_budget/query_bytes))
        : (std::max)(size_t(1),(std::min)(size_t(1024),(tile_budget-row_bytes)/(query_bytes+row_bytes)));
    const auto peer_rows = flat ? size_t(128)
        : (std::max)(size_t(1),(std::min)(size_t(1024),(tile_budget-query_rows*query_bytes)/row_bytes));
    const auto minimum_probes = (std::min)(lists,(std::max)(size_t(6),(lists+5)/6));
    const auto minimum_peers = (std::min)(valid-1,(std::max)(k*16,size_t(256)));
    const bool prefilter = all_unit && dimension <= CATALOGUE_DOT_PREFILTER_MAX_DIM;

    const auto search_tile = [&](size_t tile) {
        const auto begin = tile*query_rows, n = (std::min)(query_rows,valid-begin);
        std::vector<float> query_vectors, peer_vectors, buffer;
        if (!flat) query_vectors.reserve(n*dimension);
        std::vector<std::vector<KnnHit>> heaps(n);
        std::vector<RankedList> ranked(lists);
        std::vector<Probe> probes;
        for (size_t q=0;q<n;++q) {
            interrupt();
            const float *vector = vector_of(begin+q,buffer);
            if (!flat) query_vectors.insert(query_vectors.end(),vector,vector+dimension);
            heaps[q].reserve(k+1);
            for (size_t list=0;list<lists;++list)
                ranked[list] = {-CatalogueDotScore(vector,centroids.data()+list*dimension,dimension),static_cast<uint32_t>(list)};
            std::sort(ranked.begin(),ranked.end());
            size_t peers = 0;
            for (size_t rank=0;rank<lists && (rank < minimum_probes || peers < minimum_peers);++rank) {
                const auto bucket = ranked[rank].second;
                probes.emplace_back(bucket,static_cast<uint32_t>(q));
                peers += bucket_offsets[bucket+1]-bucket_offsets[bucket]-(row_bucket[begin+q] == bucket ? 1 : 0);
            }
        }
        // Visit each bucket once for all queries of the tile that probe it. The hits of a
        // query are a set under a strict total order, so the visiting order is irrelevant.
        std::sort(probes.begin(),probes.end());
        const float *queries = flat ? flat_vectors.data()+begin*dimension : query_vectors.data();
        for (size_t first=0;first<probes.size();) {
            const auto bucket = probes[first].first;
            auto last = first;
            while (last < probes.size() && probes[last].first == bucket) ++last;
            const auto bucket_end = bucket_offsets[bucket+1];
            for (size_t start=bucket_offsets[bucket];start<bucket_end;start+=peer_rows) {
                interrupt();
                const auto peers = (std::min)(peer_rows,bucket_end-start);
                if (!flat) {
                    peer_vectors.clear();
                    for (size_t p=0;p<peers;++p) {
                        const float *vector = vector_of(bucket_rows[start+p],buffer);
                        peer_vectors.insert(peer_vectors.end(),vector,vector+dimension);
                    }
                }
                for (auto probe=first;probe<last;++probe) {
                    const size_t q = probes[probe].second;
                    const float *query = queries+q*dimension;
                    auto &heap = heaps[q];
                    for (size_t p=0;p<peers;++p) {
                        const auto row = bucket_rows[start+p];
                        if (row == begin+q) continue;
                        const float *peer = flat ? flat_vectors.data()+row*dimension : peer_vectors.data()+p*dimension;
                        if (prefilter && heap.size() == k && ScoresBelow(query,peer,dimension,-heap.front().first)) continue;
                        OfferHit(heap,k,{-CatalogueDotScore(query,peer,dimension),valid_rows[row]});
                    }
                }
            }
            first = last;
        }
        std::vector<Pair> output;
        output.reserve(n*k);
        for (size_t q=0;q<n;++q) {
            std::sort(heaps[q].begin(),heaps[q].end());
            const auto ordinal = valid_rows[begin+q];
            for (const auto &hit : heaps[q])
                output.emplace_back((std::min)(ordinal,hit.second),(std::max)(ordinal,hit.second));
        }
        return output;
    };
    const auto tiles = (valid+query_rows-1)/query_rows;
    for (size_t batch=0;batch<tiles;batch+=workers) {
        const auto results = catalogue::ParallelMap((std::min)(workers,tiles-batch),workers,
            [&](size_t tile) { return search_tile(batch+tile); },&pool);
        for (const auto &result : results) for (const auto &pair : result) emit(pair);
    }
    return true;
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
