#pragma once

#include "anofox_text_record_formula.hpp"
#include "anofox_text_catalogue_parallel.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <numeric>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace duckdb {
namespace anofox {
namespace dedupe {
using Pair = std::pair<size_t, size_t>;
using Interrupt = std::function<void()>;

// A production caller supplies spill-backed vector reads and a spillable sink.
// This emits the directed union as canonical pairs; the relational owner sorts
// and deduplicates the stream. No similarity matrix or full-block vector copy.
template <class Read, class Emit>
void ForEachExactCandidate(size_t count, size_t dimension, size_t k, size_t workspace_bytes,
                           Read read, Emit emit, const Interrupt &interrupt, size_t workers=1) {
    if (!count) return;
    if (!dimension || !k || k > 1000) throw std::invalid_argument("invalid dedupe kNN shape");
    workers=std::max(size_t(1),std::min(workers,size_t(8)));
    const auto budget = std::min(workspace_bytes,size_t(256)*1024*1024)/workers;
    using Hit = std::pair<double,size_t>;
    const size_t vector_bytes = dimension*sizeof(float)+sizeof(std::vector<float>);
    const size_t query_bytes = vector_bytes+(k+1)*sizeof(Hit)+sizeof(std::vector<Hit>)+k*sizeof(Pair);
    if (budget < query_bytes+vector_bytes)
        throw std::runtime_error("text_dedupe_clusters: insufficient memory for dedupe workspace");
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
        std::vector<std::vector<float>> queries;
        queries.reserve(n);
        std::vector<std::vector<Hit>> heaps(n);
        for (size_t q=0;q<n;++q) {
            queries.push_back(read(begin+q));
            heaps[q].reserve(k+1);
        }
        for (size_t tile=0;tile<count;tile+=candidate_rows) {
            interrupt();
            const auto peers = std::min(candidate_rows,count-tile);
            std::vector<std::vector<float>> candidates;
            candidates.reserve(peers);
            for (size_t b=0;b<peers;++b) candidates.push_back(read(tile+b));
            for (size_t q=0;q<n;++q) {
                interrupt();
                if (queries[q].empty()) continue;
                auto &heap = heaps[q];
                for (size_t b=0;b<peers;++b) {
                    const auto a = begin+q, peer = tile+b;
                    if (a == peer || candidates[b].empty()) continue;
                    if (queries[q].size() != dimension || candidates[b].size() != dimension)
                        throw std::invalid_argument("dedupe vector dimensions differ");
                    double dot = 0;
                    for (size_t d=0;d<dimension;++d) dot += double(queries[q][d])*candidates[b][d];
                    const Hit hit {-dot,peer};
                    if (heap.size() == k && !(hit < heap.front())) continue;
                    if (heap.size() == k) { std::pop_heap(heap.begin(),heap.end()); heap.pop_back(); }
                    heap.push_back(hit);
                    std::push_heap(heap.begin(),heap.end());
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

// Evaluate contiguous a-runs concurrently; flatten in original run order.
template <class Function>
auto ScoreOrderedRuns(const std::vector<size_t> &keys,size_t workers,Function function)
    -> decltype(function(size_t(0),size_t(0))) {
    std::vector<Pair> runs;
    for (size_t begin=0;begin<keys.size();) {
        size_t end=begin+1;
        while (end<keys.size() && keys[end]==keys[begin]) ++end;
        runs.emplace_back(begin,end); begin=end;
    }
    auto outputs=catalogue::ParallelMap(runs.size(),workers,[&](size_t i) { return function(runs[i].first,runs[i].second); });
    decltype(function(size_t(0),size_t(0))) result;
    for (auto &output : outputs) for (auto &value : output) result.push_back(std::move(value));
    return result;
}

using Orientation = text_match::Orientation;
struct PairScore {
    Orientation chosen;
    std::string score_orientation, veto_reason, veto_orientation;
    bool is_edge = false;
};
template <class Scorer>
PairScore ScorePair(size_t a, size_t b, double threshold, Scorer scorer) {
    auto forward = scorer(a,b), reverse = scorer(b,a);
    bool choose_reverse = forward.status == "ok" &&
        (reverse.status != "ok" || (reverse.score && forward.score && *reverse.score > *forward.score));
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
} // namespace dedupe
} // namespace anofox
} // namespace duckdb
