#include "catch.hpp"
#include "anofox_text_dedupe_kernel.hpp"
#include <cstring>
#include <stdexcept>
#include "duckdb.hpp"
#include "anofox_text_dedupe_storage.hpp"

using namespace duckdb::anofox::dedupe;

// Test sink for the production tiled streaming kernel (no alternate algorithm).
static std::vector<Pair> Collect(const std::vector<std::vector<float>> &vectors,size_t k) {
    std::vector<Pair> pairs;
    size_t dimension=0;
    for (const auto &v : vectors) if (!v.empty()) { dimension=v.size(); break; }
    if (dimension) ForEachExactCandidate(vectors.size(),dimension,k,256*1024*1024,
        [&](size_t i) { return vectors[i]; },[&](Pair pair) { pairs.push_back(pair); },[] {});
    std::sort(pairs.begin(),pairs.end());
    pairs.erase(std::unique(pairs.begin(),pairs.end()),pairs.end());
    return pairs;
}

TEST_CASE("dedupe exact kNN typed-ordinal ties and bidirectional union", "[text-dedupe]") {
    // Ordinals already represent ascending typed IDs. Row 2 selects row 0;
    // retaining only mutual neighbours would incorrectly discard (0,2).
    std::vector<std::vector<float>> vectors {{1,0},{1,0},{1,0},{0,1}};
    auto pairs = Collect(vectors,1);
    REQUIRE(pairs == std::vector<Pair> {{0,1},{0,2},{0,3}});
    CHECK(Collect({},1).empty());
    CHECK(Collect({{1,0}},1).empty());
    CHECK(Collect(vectors,1000).size() == 6);
}

TEST_CASE("dedupe union minima and best incident accepted edge", "[text-dedupe]") {
    duckdb::DuckDB db(nullptr);
    duckdb::Connection con(db);
    ManagedComponents state(duckdb::BufferManager::GetBufferManager(*con.context),5);
    state.Accept(3,4,.9);
    state.Accept(2,3,.9);
    state.Accept(0,2,.8);
    CHECK(state.Root(4) == 0);
    CHECK(state.Get(state.Root(4)).size == 4);
    CHECK(state.Get(4).best_peer == 3); // Never the unscored component minimum.
    CHECK(state.Get(3).best_peer == 2); // Equal score picks lower typed ID.
    CHECK(state.Get(state.Root(1)).size == 1);
    CHECK_FALSE(state.Get(1).has_best);
}

TEST_CASE("dedupe both orientations veto independently of winning diagnostics", "[text-dedupe]") {
    auto scorer = [](size_t a, size_t b) {
        Orientation result;
        result.status = "ok";
        result.score = a < b ? .95 : .8;
        result.strict_conflicts = a > b ? 1 : 0;
        return result;
    };
    auto pair = ScorePair(0,1,.5,scorer);
    CHECK(pair.score_orientation == "a_to_b");
    CHECK(pair.chosen.strict_conflicts == 0);
    CHECK(pair.veto_reason == "strict_conflict");
    CHECK(pair.veto_orientation == "b_to_a");
    CHECK_FALSE(pair.is_edge);
    auto kinds = [](size_t a, size_t b) {
        Orientation result;
        result.status = "ok";
        result.score = 1;
        result.kind_conflict = a < b;
        result.strict_conflicts = a > b;
        return result;
    };
    auto both = ScorePair(0,1,0,kinds);
    CHECK(both.veto_reason == "strict_conflict;kind_conflict");
    CHECK(both.veto_orientation == "both");
    CHECK_FALSE(both.is_edge);
}

TEST_CASE("dedupe abstention precedence and threshold equality", "[text-dedupe]") {
    auto scorer = [](size_t, size_t) {
        Orientation result;
        result.status = "ok";
        result.score = .5;
        return result;
    };
    CHECK(ScorePair(0,1,.5,scorer).is_edge);
    CHECK_FALSE(ScorePair(0,1,.50001,scorer).is_edge);
    auto abstain = [&](size_t a, size_t b) {
        auto result = scorer(a,b);
        if (a>b) { result.status = "insufficient"; result.score.reset(); }
        return result;
    };
    auto pair = ScorePair(0,1,0,abstain);
    CHECK(pair.score_orientation == "b_to_a");
    CHECK_FALSE(pair.chosen.score.has_value());
    CHECK_FALSE(pair.is_edge);
}

TEST_CASE("dedupe exact tiles preserve ties across workspace sizes", "[text-dedupe]") {
    std::vector<std::vector<float>> vectors {{1,0},{1,0},{0,1},{0,1},{-1,0},{}};
    const auto expected = Collect(vectors,2);
    for (size_t bytes : {size_t(256),size_t(1024),size_t(256)*1024*1024}) {
        std::vector<Pair> pairs;
        ForEachExactCandidate(vectors.size(),2,2,bytes,[&](size_t i) { return vectors[i]; },
            [&](Pair pair) { pairs.push_back(pair); },[] {});
        std::sort(pairs.begin(),pairs.end());
        pairs.erase(std::unique(pairs.begin(),pairs.end()),pairs.end());
        CHECK(pairs == expected);
    }
    CHECK_THROWS_WITH(ForEachExactCandidate(vectors.size(),2,2,1,[&](size_t i) { return vectors[i]; },
        [](Pair) {},[] {}),"text_dedupe_clusters: insufficient memory for dedupe workspace");
}
