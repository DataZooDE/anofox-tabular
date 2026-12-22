#include "catch.hpp"
#include "duckdb.hpp"
#include "test_helpers.hpp"
#include "anofox_text_catalogue_score.hpp"
#include "anofox_text_dedupe_kernel.hpp"
#include "anofox_text_dedupe_rows.hpp"
#include "anofox_text_dedupe_candidates.hpp"
#include "anofox_function_alias.hpp"
#include "anofox_text_embed.hpp"
#include "anofox_text_runtime.hpp"
#include "duckdb/storage/buffer_manager.hpp"

#include <openssl/sha.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace duckdb;
using namespace duckdb::anofox;
using namespace duckdb::anofox::dedupe;

namespace {

std::vector<Pair> ReferenceTopK(const std::vector<std::vector<float>> &vectors, size_t dimension, size_t k) {
    using Hit = std::pair<double, size_t>;
    std::vector<Pair> expected;
    for (size_t q = 0; q < vectors.size(); ++q) {
        if (vectors[q].empty()) continue;
        std::vector<Hit> hits;
        for (size_t p = 0; p < vectors.size(); ++p) {
            if (p == q || vectors[p].empty()) continue;
            const double dot = CatalogueDotScore(vectors[q].data(), vectors[p].data(), dimension);
            hits.emplace_back(-dot, p);
        }
        std::sort(hits.begin(), hits.end());
        if (hits.size() > k) hits.resize(k);
        for (const auto &hit : hits) {
            expected.emplace_back(std::min(q, hit.second), std::max(q, hit.second));
        }
    }
    std::sort(expected.begin(), expected.end());
    expected.erase(std::unique(expected.begin(), expected.end()), expected.end());
    return expected;
}

std::vector<Pair> RunExactKernel(const std::vector<std::vector<float>> &vectors, size_t dimension, size_t k,
                                 size_t workspace_bytes, size_t workers = 1) {
    std::vector<Pair> pairs;
    ForEachExactCandidate(
        vectors.size(), dimension, k, workspace_bytes,
        [&](size_t i) { return vectors[i]; },
        [&](Pair p) { pairs.push_back(p); },
        [] {}, workers);
    std::sort(pairs.begin(), pairs.end());
    pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
    return pairs;
}

// The unsorted emission order both kernel strategies promise: queries ascending,
// best hit first, one pair per directed hit.
std::vector<Pair> ReferenceStream(const std::vector<std::vector<float>> &vectors, size_t dimension, size_t k) {
    std::vector<Pair> expected;
    for (size_t q = 0; q < vectors.size(); ++q) {
        if (vectors[q].empty()) continue;
        std::vector<std::pair<double, size_t>> hits;
        for (size_t p = 0; p < vectors.size(); ++p) {
            if (p == q || vectors[p].empty()) continue;
            hits.emplace_back(-CatalogueDotScore(vectors[q].data(), vectors[p].data(), dimension), p);
        }
        std::sort(hits.begin(), hits.end());
        if (hits.size() > k) hits.resize(k);
        for (const auto &hit : hits) expected.emplace_back(std::min(q, hit.second), std::max(q, hit.second));
    }
    return expected;
}

std::vector<Pair> ExactKernelStream(const std::vector<std::vector<float>> &vectors, size_t dimension, size_t k,
                                    size_t workspace_bytes, size_t workers) {
    std::vector<Pair> pairs;
    ForEachExactCandidate(
        vectors.size(), dimension, k, workspace_bytes,
        [&](size_t i) { return vectors[i]; },
        [&](Pair p) { pairs.push_back(p); },
        [] {}, workers);
    return pairs;
}

bool ExtensionAvailable(Connection &con, const std::string &name) {
    auto res = con.Query("SELECT installed, loaded FROM duckdb_extensions() WHERE extension_name = '" + name + "'");
    if (!res || res->HasError()) return false;
    auto chunk = res->Fetch();
    if (!chunk || chunk->size() == 0) return false;
    const auto installed = !chunk->GetValue(0, 0).IsNull() && chunk->GetValue(0, 0).GetValue<bool>();
    const auto loaded = !chunk->GetValue(1, 0).IsNull() && chunk->GetValue(1, 0).GetValue<bool>();
    return installed || loaded;
}

void PopulateNormalizedBlock(PreparedRows &rows, size_t count, size_t dimension = 768) {
    for (size_t i = 0; i < count; ++i) {
        StoredRecord record;
        record.id = Value::BIGINT(static_cast<int64_t>(i));
        record.block = 0;
        record.retrieval.assign(dimension, 0.0F);
        const size_t primary = i % 16;
        const size_t secondary = 16 + (i % 8);
        record.retrieval[primary] = 0.8F;
        record.retrieval[secondary] = 0.6F;
        rows.Append(record);
    }
}

} // namespace

TEST_CASE("test/cpp/dedupe exact flat-tile kernel matches CatalogueDotScore across dims, masks, ties, and tile sizes",
          "[text-dedupe]") {
    const auto layout = ComputeKnnWorkspaceLayout(768, 1000);
    CHECK(layout.vector_bytes == 768 * sizeof(float) + sizeof(uint8_t));
    CHECK(layout.minimum_bytes > 31250);

    // Non-multiple of 8 dimensions, negative dot products, NaN dot clamping, and empty masks.
    const float nan_val = std::numeric_limits<float>::quiet_NaN();
    for (size_t dim : {size_t(3), size_t(7), size_t(11)}) {
        std::vector<std::vector<float>> vectors;
        for (size_t r = 0; r < 10; ++r) {
            if (r == 2 || r == 7) {
                vectors.emplace_back(); // empty mask: must be skipped, not zero-filled
                continue;
            }
            std::vector<float> v(dim, 0.0F);
            if (r == 0) {
                v[0] = -1.0F;
                v[dim - 1] = 0.25F;
            } else if (r == 1) {
                v[0] = 0.5F;
                v[dim - 1] = -0.25F; // negative dot vs row 0; would lose to zero-filled empty row if not masked
            } else if (r == 5) {
                v[0] = nan_val; // NaN dot clamps to 0.0 in CatalogueDotScore
            } else {
                v[r % dim] = (r % 2 == 0 ? 0.75F : -0.5F);
                v[(r + 1) % dim] = 0.25F;
            }
            vectors.push_back(std::move(v));
        }

        const auto expected = ReferenceTopK(vectors, dim, 2);
        const auto min_bytes = ComputeKnnWorkspaceLayout(dim, 2).minimum_bytes;
        for (size_t bytes : {min_bytes, min_bytes * 2, size_t(4096), size_t(1024 * 1024)}) {
            for (size_t workers : {size_t(1), size_t(4)}) {
                INFO("dim=" << dim << " bytes=" << bytes << " workers=" << workers);
                CHECK(RunExactKernel(vectors, dim, 2, bytes, workers) == expected);
            }
        }
    }

    // 768-dim parity with non-unit / negative / tie entries.
    {
        constexpr size_t dim = 768;
        std::vector<std::vector<float>> vectors(12);
        for (size_t r = 0; r < vectors.size(); ++r) {
            if (r == 4) continue; // empty mask
            vectors[r].assign(dim, 0.0F);
            for (size_t d = 0; d < dim; ++d) {
                vectors[r][d] = ((r < 4 ? 1.0F : (r % 2 == 0 ? 0.5F : -0.5F)) /
                                 static_cast<float>((d % 17) + 1));
            }
        }
        const auto expected = ReferenceTopK(vectors, dim, 3);
        const auto min_bytes = ComputeKnnWorkspaceLayout(dim, 3).minimum_bytes;
        for (size_t bytes : {min_bytes, min_bytes * 3, size_t(256 * 1024)}) {
            CHECK(RunExactKernel(vectors, dim, 3, bytes, 1) == expected);
            CHECK(RunExactKernel(vectors, dim, 3, bytes, 4) == expected);
        }
    }

    // Tie-breaking preserves smallest peer ordinal on equal CatalogueDotScore.
    {
        std::vector<std::vector<float>> ties {{1, 0, 0}, {1, 0, 0}, {1, 0, 0}, {1, 0, 0}, {0, 1, 0}};
        // k = 1: row 0 -> 1; rows 1,2,3 -> 0; row 4 -> 0 (all ties at 0.0 pick peer 0)
        CHECK(RunExactKernel(ties, 3, 1, 4096, 1) == std::vector<Pair>{{0, 1}, {0, 2}, {0, 3}, {0, 4}});
    }

    // Dimension mismatch throws std::invalid_argument.
    {
        std::vector<std::vector<float>> mismatch {{1.0F, 0.0F, 0.0F}, {1.0F, 0.0F}};
        CHECK_THROWS_AS(RunExactKernel(mismatch, 3, 1, 4096, 1), std::invalid_argument);
    }
}

TEST_CASE("test/cpp/dedupe symmetric upper-triangle kNN emits the exact stream of the low-memory kernel",
          "[text-dedupe]") {
    constexpr size_t dim = 5;
    constexpr size_t high_bytes = size_t(64) * 1024 * 1024;
    const auto make_vectors = [&](size_t count) {
        std::vector<std::vector<float>> vectors(count);
        for (size_t r = 0; r < count; ++r) {
            if (r % 7 == 3) continue; // no usable text: never a query, never a peer
            vectors[r].assign(dim, 0.0F);
            if (r % 3 == 0) {
                vectors[r][(r / 3) % 2] = 1.0F; // long tie runs over all tiles
            } else {
                for (size_t d = 0; d < dim; ++d)
                    vectors[r][d] = static_cast<float>(static_cast<int>((r * (d + 3) + d) % 29) - 14) * 0.0625F;
            }
            if (r == 5) vectors[r][0] = std::numeric_limits<float>::quiet_NaN();
        }
        return vectors;
    };

    // Odd and even sizes; from 300 rows on, a serial pass spans several 256-row tiles.
    for (size_t count : {size_t(1), size_t(2), size_t(3), size_t(8), size_t(9), size_t(64), size_t(65), size_t(300),
                         size_t(517)}) {
        const auto vectors = make_vectors(count);
        for (size_t k : {size_t(1), size_t(3), size_t(20), size_t(1000)}) {
            const auto low_bytes = ComputeKnnWorkspaceLayout(dim, k).minimum_bytes;
            const auto serial = ComputeSymmetricKnnLayout(count, dim, k, high_bytes, 1);
            const auto parallel = ComputeSymmetricKnnLayout(count, dim, k, high_bytes, 4);
            INFO("count=" << count << " k=" << k);
            // The budgets really select the two strategies this test compares.
            if (count > 1) {
                REQUIRE(serial.tile_rows > 0);
                REQUIRE(parallel.tile_rows > 0);
            }
            if (count > 256) CHECK(serial.tile_rows < count);
            if (count >= 64) CHECK(parallel.workers == 4);
            if (k <= 3 || count >= 64) {
                REQUIRE(ComputeSymmetricKnnLayout(count, dim, k, low_bytes, 1).tile_rows == 0);
            }

            const auto expected = ReferenceStream(vectors, dim, k);
            for (size_t bytes : {low_bytes, low_bytes * 4, high_bytes}) {
                for (size_t workers : {size_t(1), size_t(4)}) {
                    INFO("bytes=" << bytes << " workers=" << workers);
                    CHECK(ExactKernelStream(vectors, dim, k, bytes, workers) == expected);
                }
            }
            CHECK(RunExactKernel(vectors, dim, k, high_bytes, 4) == ReferenceTopK(vectors, dim, k));
        }
    }

    // Only empty vectors: nothing to compare.
    CHECK(ExactKernelStream(std::vector<std::vector<float>>(9), dim, 2, high_bytes, 4).empty());

    // Errors of a worker reach the caller, whichever tile they happen in.
    auto mismatch = make_vectors(300);
    mismatch.back().assign(dim + 1, 1.0F);
    CHECK_THROWS_AS(ExactKernelStream(mismatch, dim, 2, high_bytes, 1), std::invalid_argument);
    CHECK_THROWS_AS(ExactKernelStream(mismatch, dim, 2, high_bytes, 4), std::invalid_argument);
    const auto vectors = make_vectors(300);
    CHECK_THROWS_AS(ForEachExactCandidate(
                        vectors.size(), dim, 2, high_bytes, [&](size_t i) { return vectors[i]; }, [](Pair) {},
                        [] { throw std::runtime_error("interrupted"); }, 4),
                    std::runtime_error);
}

TEST_CASE("test/cpp/dedupe PreparedRows stores field embeddings in ManagedFloatStore without BLOB encoding",
          "[text-dedupe]") {
    const auto meta_type = FieldEmbeddingMetaType();
    REQUIRE(meta_type.id() == LogicalTypeId::STRUCT);
    const auto &children = StructType::GetChildTypes(meta_type);
    REQUIRE(children.size() == 3);
    CHECK(children[0].first == "slot");
    CHECK(children[0].second.id() == LogicalTypeId::UBIGINT);
    CHECK(children[1].first == "dim");
    CHECK(children[1].second.id() == LogicalTypeId::UINTEGER);
    CHECK(children[2].first == "truncated");
    CHECK(children[2].second.id() == LogicalTypeId::BOOLEAN);

    DuckDB db(nullptr);
    Connection con(db);
    REQUIRE_FALSE(con.Query("SET temp_directory='" + TestCreatePath("dedupe-field-vecs-spill") + "'")->HasError());
    REQUIRE_FALSE(con.Query("SET memory_limit='12MB'")->HasError());

    // Reject dim > 768 on field embeddings.
    {
        PreparedRows invalid_store(*con.context, LogicalTypeId::BIGINT);
        StoredRecord bad;
        bad.id = Value::BIGINT(1);
        bad.block = 0;
        text_match::PreparedRecordField f;
        f.kind = "free_text";
        f.status = f.input_status = "ok";
        bad.fields.push_back(f);
        bad.embeddings.push_back({std::vector<float>(769, 0.25F), false});
        CHECK_THROWS_AS(invalid_store.Append(bad), InternalException);
    }

    // Round-trip varied dims (1, 13, 768) plus empty (dim == 0) with truncated=true/false, across spill.
    PreparedRows store(*con.context, LogicalTypeId::BIGINT);
    auto make_field = [](const std::string &kind) {
        text_match::PreparedRecordField field;
        field.original = "sample";
        field.text = field.normalized = "sample";
        field.kind = kind;
        field.input_status = field.status = "ok";
        return field;
    };

    // Distinct per row: equal vectors of equal texts would be interned into one slot.
    const auto vec768 = [](size_t row) {
        std::vector<float> vector(768);
        for (size_t d = 0; d < 768; ++d) vector[d] = static_cast<float>(d % 23) * 0.03125F - 0.25F;
        vector[0] = static_cast<float>(row) * 1e-4F;
        return vector;
    };
    const std::vector<float> vec13 {0.1F, -0.2F, 0.3F, -0.4F, 0.5F, -0.6F, 0.7F, -0.8F, 0.9F, -1.0F, 0.25F, -0.125F, 0.0625F};
    const std::vector<float> vec1 {-0.75F};

    auto &manager = BufferManager::GetBufferManager(*con.context);
    constexpr size_t total_rows = 1800; // packed vectors plus prepared rows exceed the memory limit
    for (size_t i = 0; i < total_rows; ++i) {
        StoredRecord row;
        row.id = Value::BIGINT(static_cast<int64_t>(i));
        row.block = 0;
        row.fields = {make_field("free_text"), make_field("free_text"), make_field("identifier"),
                      make_field("free_text"), make_field("free_text")};
        // Slot 0: dim=13, truncated=false
        // Slot 1: empty (dim=0), truncated=true (must preserve truncated without touching field_vectors)
        // Slot 2: empty (dim=0), truncated=false
        // Slot 3: dim=768, truncated=true
        // Slot 4: dim=1, truncated=false
        row.embeddings = {
            {vec13, false},
            {{}, true},
            {{}, false},
            {vec768(i), true},
            {vec1, false},
        };
        store.Append(row);
    }
    CHECK(manager.GetUsedSwap() > 0);
    CHECK(store.StoredFieldVectorCount() == total_rows + 2);
    CHECK(store.StoredFieldFloatCount() == total_rows * 768 + 13 + 1);

    PreparedRows::Reader reader(store);
    for (size_t ordinal : {size_t(0), size_t(1), size_t(511), size_t(512), size_t(total_rows - 1)}) {
        const auto via_get = store.Get(ordinal);
        const auto via_reader = reader.GetForScoring(ordinal);
        for (const auto *rec : {&via_get, &via_reader}) {
            REQUIRE(rec->embeddings.size() == 5);
            CHECK(rec->embeddings[0].vector == vec13);
            CHECK_FALSE(rec->embeddings[0].truncated);
            CHECK(rec->embeddings[1].vector.empty());
            CHECK(rec->embeddings[1].truncated);
            CHECK(rec->embeddings[2].vector.empty());
            CHECK_FALSE(rec->embeddings[2].truncated);
            CHECK(rec->embeddings[3].vector == vec768(ordinal));
            CHECK(rec->embeddings[3].truncated);
            CHECK(rec->embeddings[4].vector == vec1);
            CHECK_FALSE(rec->embeddings[4].truncated);
        }
    }
}

TEST_CASE("test/cpp/dedupe RetrievalBackend routing, Exact determinism, ANN probe, and fallback", "[text-dedupe]") {
    STATIC_REQUIRE(ANN_BLOCK_THRESHOLD == 2048);

    // 1. <= 2048 rows under Auto matches Exact, and Exact is deterministic across thread counts.
    {
        DuckDB db(nullptr);
        Connection con(db);
        PreparedRows rows(*con.context, LogicalTypeId::BIGINT);
        PopulateNormalizedBlock(rows, 2050);

        REQUIRE_FALSE(con.Query("SET threads=1")->HasError());
        BlockCandidates exact_t1(*con.context, rows, 0, 2050, 5, RetrievalBackend::Exact);
        BlockCandidates small_exact(*con.context, rows, 0, ANN_BLOCK_THRESHOLD, 5, RetrievalBackend::Exact);
        BlockCandidates small_auto(*con.context, rows, 0, ANN_BLOCK_THRESHOLD, 5, RetrievalBackend::Auto);
        REQUIRE(small_auto.Count() == small_exact.Count());
        for (size_t i = 0; i < small_auto.Count(); ++i) {
            CHECK(small_auto.Get(i) == small_exact.Get(i));
        }

        REQUIRE_FALSE(con.Query("SET threads=4")->HasError());
        BlockCandidates exact_t4(*con.context, rows, 0, 2050, 5, RetrievalBackend::Exact);
        REQUIRE(exact_t4.Count() == exact_t1.Count());
        for (size_t i = 0; i < exact_t1.Count(); ++i) {
            CHECK(exact_t4.Get(i) == exact_t1.Get(i));
        }
    }

    // 2. When neither duckir nor vss is installed locally (isolated extension_directory),
    //    explicit DuckIR/Vss throw and Auto uses the built-in ANN on > 2048 rows, which
    //    finds the exact neighbours of clustered vectors.
    {
        DuckDB db(nullptr);
        Connection con(db);
        const auto empty_ext_dir = TestCreatePath("dedupe-no-ann-exts");
        REQUIRE_FALSE(con.Query("SET extension_directory='" + empty_ext_dir + "'")->HasError());

        PreparedRows rows(*con.context, LogicalTypeId::BIGINT);
        PopulateNormalizedBlock(rows, 2050);

        CHECK_THROWS_AS(BlockCandidates(*con.context, rows, 0, 2050, 5, RetrievalBackend::DuckIR), Exception);
        CHECK_THROWS_AS(BlockCandidates(*con.context, rows, 0, 2050, 5, RetrievalBackend::Vss), Exception);

        BlockCandidates exact(*con.context, rows, 0, 2050, 5, RetrievalBackend::Exact);
        BlockCandidates auto_fallback(*con.context, rows, 0, 2050, 5, RetrievalBackend::Auto);
        REQUIRE(auto_fallback.Count() == exact.Count());
        for (size_t i = 0; i < exact.Count(); ++i) {
            CHECK(auto_fallback.Get(i) == exact.Get(i));
        }
    }

    // 3. Dynamic probe of duckdb_extensions() + IS_DUCKDB_2_OR_LATER for live DuckIR / VSS / Auto.
    {
        DuckDB db(nullptr);
        Connection con(db);
        PreparedRows rows(*con.context, LogicalTypeId::BIGINT);
        PopulateNormalizedBlock(rows, 2050);

        if constexpr (!IS_DUCKDB_2_OR_LATER) {
            CHECK_THROWS_AS(BlockCandidates(*con.context, rows, 0, 2050, 5, RetrievalBackend::DuckIR), Exception);
            CHECK_THROWS_AS(BlockCandidates(*con.context, rows, 0, 2050, 5, RetrievalBackend::Vss), Exception);
            BlockCandidates exact(*con.context, rows, 0, 2050, 5, RetrievalBackend::Exact);
            BlockCandidates auto_v1(*con.context, rows, 0, 2050, 5, RetrievalBackend::Auto);
            REQUIRE(auto_v1.Count() == exact.Count());
        } else {
            const bool has_duckir = ExtensionAvailable(con, "duckir");
            const bool has_vss = ExtensionAvailable(con, "vss");

            if (has_duckir) {
                BlockCandidates duckir(*con.context, rows, 0, 2050, 5, RetrievalBackend::DuckIR);
                CHECK(duckir.Count() > 0);
                for (size_t i = 0; i < duckir.Count(); ++i) {
                    const auto p = duckir.Get(i);
                    CHECK(p.first < p.second);
                    CHECK(p.second < 2050);
                }
            } else {
                CHECK_THROWS_AS(BlockCandidates(*con.context, rows, 0, 2050, 5, RetrievalBackend::DuckIR),
                                InvalidInputException);
            }

            if (has_vss) {
                BlockCandidates vss(*con.context, rows, 0, 2050, 5, RetrievalBackend::Vss);
                CHECK(vss.Count() > 0);
                for (size_t i = 0; i < vss.Count(); ++i) {
                    const auto p = vss.Get(i);
                    CHECK(p.first < p.second);
                    CHECK(p.second < 2050);
                }
            } else {
                CHECK_THROWS_AS(BlockCandidates(*con.context, rows, 0, 2050, 5, RetrievalBackend::Vss),
                                InvalidInputException);
            }

            BlockCandidates auto_v2(*con.context, rows, 0, 2050, 5, RetrievalBackend::Auto);
            CHECK(auto_v2.Count() > 0);
            for (size_t i = 0; i < auto_v2.Count(); ++i) {
                const auto p = auto_v2.Get(i);
                CHECK(p.first < p.second);
                CHECK(p.second < 2050);
            }

            // 4. All-identical > 2048-row block: Auto falls back past DuckIR; explicit DuckIR rejects zero-variance.
            PreparedRows identical_rows(*con.context, LogicalTypeId::BIGINT);
            for (size_t i = 0; i < 2100; ++i) {
                StoredRecord record;
                record.id = Value::BIGINT(static_cast<int64_t>(i));
                record.block = 0;
                record.retrieval.assign(768, 0.0F);
                record.retrieval[0] = 0.8F;
                record.retrieval[1] = 0.6F;
                identical_rows.Append(record);
            }
            BlockCandidates auto_identical(*con.context, identical_rows, 0, 2100, 20, RetrievalBackend::Auto);
            CHECK(auto_identical.Count() > 0);
            for (size_t i = 0; i < auto_identical.Count(); ++i) {
                const auto p = auto_identical.Get(i);
                CHECK(p.first < p.second);
                CHECK(p.second < 2100);
            }
            if (has_duckir) {
                CHECK_THROWS_WITH(
                    BlockCandidates(*con.context, identical_rows, 0, 2100, 20, RetrievalBackend::DuckIR),
                    Catch::Matchers::Contains("all vectors are identical"));
            }
        }
    }
}

namespace {

// SplitMix64: the std distributions are implementation-defined, this is not.
class TestRandom {
    uint64_t state;

public:
    explicit TestRandom(uint64_t seed) : state(seed) {}
    uint64_t Next() {
        uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }
    // Uniform in [-1, 1).
    float Uniform() { return static_cast<float>(static_cast<double>(Next() >> 40) / 8388608.0 - 1.0); }
};

std::vector<float> Unit(std::vector<float> vector) {
    double norm = 0;
    for (const auto value : vector) norm += static_cast<double>(value) * value;
    norm = std::sqrt(norm);
    for (auto &value : vector) value = static_cast<float>(value / norm);
    return vector;
}

std::vector<float> RandomUnit(TestRandom &random, size_t dimension) {
    std::vector<float> vector(dimension);
    for (auto &value : vector) value = random.Uniform();
    return Unit(std::move(vector));
}

// Rows i and i + pairs are near-duplicates with a cosine of about 0.95; all others are unrelated.
std::vector<std::vector<float>> PlantedPairs(size_t pairs, size_t dimension) {
    TestRandom random(42);
    std::vector<std::vector<float>> vectors(2 * pairs);
    for (size_t i = 0; i < pairs; ++i) {
        vectors[i] = RandomUnit(random, dimension);
        auto near = RandomUnit(random, dimension);
        for (size_t d = 0; d < dimension; ++d) near[d] = vectors[i][d] + 0.33F * near[d];
        vectors[i + pairs] = Unit(std::move(near));
    }
    return vectors;
}

double PlantedRecall(std::vector<Pair> stream, size_t pairs) {
    std::sort(stream.begin(), stream.end());
    size_t found = 0;
    for (size_t i = 0; i < pairs; ++i) found += std::binary_search(stream.begin(), stream.end(), Pair {i, i + pairs});
    return static_cast<double>(found) / static_cast<double>(pairs);
}

struct AnnRun {
    bool completed = false;
    std::vector<Pair> stream;
};

AnnRun RunAnn(const std::vector<std::vector<float>> &vectors, size_t dimension, size_t k, size_t workspace_bytes,
              size_t workers) {
    AnnRun run;
    run.completed = ForEachBuiltinAnnCandidate(
        vectors.size(), dimension, k, workspace_bytes, [&](size_t i) { return vectors[i]; },
        [&](Pair p) { run.stream.push_back(p); }, [] {}, workers);
    return run;
}

void AppendRetrievalRows(PreparedRows &rows, const std::vector<std::vector<float>> &vectors) {
    for (size_t i = 0; i < vectors.size(); ++i) {
        StoredRecord record;
        record.id = Value::BIGINT(static_cast<int64_t>(i));
        record.block = 0;
        record.retrieval = vectors[i];
        rows.Append(record);
    }
}

std::vector<Pair> Stream(BlockCandidates &candidates) {
    std::vector<Pair> pairs;
    for (size_t i = 0; i < candidates.Count(); ++i) pairs.push_back(candidates.Get(i));
    return pairs;
}

constexpr size_t ANN_WORKSPACE = size_t(64) * 1024 * 1024;

} // namespace

TEST_CASE("test/cpp/dedupe built-in ANN finds planted near-duplicates independently of the workers", "[text-dedupe]") {
    constexpr size_t pairs = 1100, count = 2 * pairs, dim = 64, k = 5;
    auto vectors = PlantedPairs(pairs, dim);

    // 1 MiB cannot hold a flat copy of all vectors: the kernel then reads them on demand.
    constexpr size_t tight = size_t(1024) * 1024;
    STATIC_REQUIRE(tight / 2 / (dim * sizeof(float)) < count);
    for (size_t bytes : {ANN_WORKSPACE, tight}) {
        INFO("bytes=" << bytes);
        const auto serial = RunAnn(vectors, dim, k, bytes, 1);
        REQUIRE(serial.completed);
        CHECK(serial.stream.size() == count * k);
        CHECK(std::all_of(serial.stream.begin(), serial.stream.end(),
                          [&](const Pair &p) { return p.first < p.second && p.second < count; }));
        CHECK(PlantedRecall(serial.stream, pairs) >= 0.95);
        for (size_t workers : {size_t(4), size_t(16)}) {
            const auto parallel = RunAnn(vectors, dim, k, bytes, workers);
            CHECK(parallel.completed);
            CHECK(parallel.stream == serial.stream);
        }
    }

    // Vectors beyond unit norm and nonfinite ones disable the prefilter, not the search.
    for (auto &value : vectors[11]) value *= 3.0F;
    vectors[12][0] = std::numeric_limits<float>::quiet_NaN();
    const auto serial = RunAnn(vectors, dim, k, ANN_WORKSPACE, 1);
    REQUIRE(serial.completed);
    CHECK(PlantedRecall(serial.stream, pairs) >= 0.95);
    CHECK(RunAnn(vectors, dim, k, ANN_WORKSPACE, 4).stream == serial.stream);
}

TEST_CASE("test/cpp/dedupe built-in ANN matches the exact stream on clusters and declines degenerate blocks",
          "[text-dedupe]") {
    constexpr size_t dim = 32;
    // 16 equal clusters with missing vectors in between.
    std::vector<std::vector<float>> clustered(2100);
    for (size_t i = 0; i < clustered.size(); ++i) {
        if (i % 50 == 7) continue;
        clustered[i].assign(dim, 0.0F);
        clustered[i][i % 16] = 0.8F;
        clustered[i][16 + i % 8] = 0.6F;
    }
    const auto ann = RunAnn(clustered, dim, 5, ANN_WORKSPACE, 4);
    REQUIRE(ann.completed);
    CHECK(ann.stream == ExactKernelStream(clustered, dim, 5, ANN_WORKSPACE, 4));

    const auto declines = [&](const std::vector<std::vector<float>> &vectors, size_t bytes) {
        const auto run = RunAnn(vectors, dim, 5, bytes, 4);
        return !run.completed && run.stream.empty();
    };
    std::vector<float> axis(dim, 0.0F);
    axis[0] = 1.0F;
    std::vector<std::vector<float>> identical(2100, axis);
    CHECK(declines(identical, ANN_WORKSPACE));
    CHECK(declines(std::vector<std::vector<float>>(2100, std::vector<float>(dim, 0.0F)), ANN_WORKSPACE));
    // Different bits, but one centroid covers all of them.
    auto nearly_identical = identical;
    for (size_t i = 0; i < nearly_identical.size(); ++i) nearly_identical[i][1] = static_cast<float>(i % 7) * 1e-5F;
    CHECK(declines(nearly_identical, ANN_WORKSPACE));
    // One bucket holds more than three quarters of the rows.
    auto dominated = nearly_identical;
    for (size_t i = 1800; i < dominated.size(); ++i) {
        dominated[i].assign(dim, 0.0F);
        dominated[i][2 + i % 8] = 1.0F;
    }
    CHECK(declines(dominated, ANN_WORKSPACE));
    CHECK(declines(clustered, 16 * 1024)); // no room for the index

    // Fewer than two vectors: complete, without a pair.
    std::vector<std::vector<float>> single(2100);
    single[3] = axis;
    const auto none = RunAnn(single, dim, 5, ANN_WORKSPACE, 4);
    CHECK(none.completed);
    CHECK(none.stream.empty());

    auto mismatch = clustered;
    mismatch.back().assign(dim + 1, 0.5F);
    CHECK_THROWS_AS(RunAnn(mismatch, dim, 5, ANN_WORKSPACE, 4), std::invalid_argument);
    CHECK_THROWS_AS(RunAnn(clustered, dim, 0, ANN_WORKSPACE, 4), std::invalid_argument);
    CHECK_THROWS_AS(RunAnn(clustered, dim, 1001, ANN_WORKSPACE, 4), std::invalid_argument);
    std::atomic<size_t> polls {0};
    CHECK_THROWS_AS(ForEachBuiltinAnnCandidate(
                        clustered.size(), dim, 5, ANN_WORKSPACE, [&](size_t i) { return clustered[i]; }, [](Pair) {},
                        [&] { if (++polls > 40) throw std::runtime_error("interrupted"); }, 4),
                    std::runtime_error);
}

TEST_CASE("test/cpp/dedupe Auto uses the built-in ANN above the threshold while Exact stays exact", "[text-dedupe]") {
    constexpr size_t pairs = 1100, count = 2 * pairs, dim = 64, k = 5;
    DuckDB db(nullptr);
    Connection con(db);
    REQUIRE_FALSE(con.Query("SET extension_directory='" + TestCreatePath("dedupe-builtin-ann-exts") + "'")->HasError());

    const auto vectors = PlantedPairs(pairs, dim);
    PreparedRows rows(*con.context, LogicalTypeId::BIGINT);
    AppendRetrievalRows(rows, vectors);
    REQUIRE_FALSE(con.Query("SET threads=1")->HasError());
    BlockCandidates auto_serial(*con.context, rows, 0, count, k, RetrievalBackend::Auto);
    REQUIRE_FALSE(con.Query("SET threads=4")->HasError());
    BlockCandidates auto_parallel(*con.context, rows, 0, count, k, RetrievalBackend::Auto);
    BlockCandidates exact(*con.context, rows, 0, count, k, RetrievalBackend::Exact);
    const auto approximate = Stream(auto_serial);
    CHECK(approximate.size() == count * k);
    CHECK(PlantedRecall(approximate, pairs) >= 0.95);
    CHECK(Stream(auto_parallel) == approximate);
    CHECK(Stream(exact) == ReferenceStream(vectors, dim, k));

    // Zero-variance vectors: Auto falls back to the exact kernel.
    PreparedRows identical(*con.context, LogicalTypeId::BIGINT);
    AppendRetrievalRows(identical, std::vector<std::vector<float>>(2100, vectors[0]));
    BlockCandidates identical_auto(*con.context, identical, 0, 2100, k, RetrievalBackend::Auto);
    BlockCandidates identical_exact(*con.context, identical, 0, 2100, k, RetrievalBackend::Exact);
    CHECK(identical_auto.Count() == 2100 * k);
    CHECK(Stream(identical_auto) == Stream(identical_exact));
}

TEST_CASE("test/cpp/dedupe float prefilter never rejects a pair that reaches the cutoff", "[text-dedupe]") {
    TestRandom random(7);
    for (size_t dim : {size_t(3), size_t(16), size_t(384), size_t(768), size_t(1024)}) {
        INFO("dim=" << dim);
        size_t inaccurate = 0, wrongly_rejected = 0, missed = 0;
        auto previous = RandomUnit(random, dim);
        for (size_t i = 0; i < 1200; ++i) {
            auto vector = RandomUnit(random, dim);
            if (i % 3 == 0) { // near-duplicates and near-opposites as well as unrelated vectors
                const float sign = i % 2 ? 1.0F : -1.0F;
                for (size_t d = 0; d < dim; ++d) vector[d] = sign * previous[d] + 0.1F * vector[d];
                vector = Unit(std::move(vector));
            }
            const auto *a = previous.data(), *b = vector.data();
            const double exact = CatalogueDotScore(a, b, dim);
            inaccurate += !(std::abs(static_cast<double>(CatalogueDotPrefilter(a, b, dim)) - exact) < CATALOGUE_DOT_PREFILTER_EPS);
            for (const double cutoff : {exact, exact - 1e-9, exact - 0.01, static_cast<double>(random.Uniform())}) {
                if (exact < cutoff) continue;
                wrongly_rejected += CatalogueDotPrefilterRejects(a, b, dim, cutoff) || ScoresBelow(a, b, dim, cutoff);
            }
            // The filter has to do something, too.
            missed += !CatalogueDotPrefilterRejects(a, b, dim, exact + 0.01);
            previous = std::move(vector);
        }
        CHECK(inaccurate == 0);
        CHECK(wrongly_rejected == 0);
        CHECK(missed == 0);
    }

    // Outside the error bound nothing is rejected, whatever the cutoff.
    for (const float special : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                                -std::numeric_limits<float>::infinity()}) {
        for (size_t position : {size_t(0), size_t(17)}) {
            std::vector<float> a(18, 0.1F), b(18, 0.1F);
            a[position] = special;
            CHECK_FALSE(CatalogueDotPrefilterRejects(a.data(), b.data(), a.size(), 1.0));
            CHECK_FALSE(WithinUnitNorm(a.data(), a.size()));
        }
    }
    const std::vector<float> wide(1025, 0.0F);
    CHECK_FALSE(CatalogueDotPrefilterRejects(wide.data(), wide.data(), wide.size(), 1.0));

    // Scores are clamped at -1: below that, a pair ties with the cutoff instead of losing.
    const std::vector<float> a {1.005F, 0.0F, 0.0F}, b {-1.005F, 0.0F, 0.0F};
    REQUIRE(WithinUnitNorm(a.data(), 3));
    REQUIRE(CatalogueDotScore(a.data(), b.data(), 3) == -1.0);
    CHECK_FALSE(CatalogueDotPrefilterRejects(a.data(), b.data(), 3, -1.0));
    CHECK_FALSE(ScoresBelow(a.data(), b.data(), 3, -1.0));
    CHECK_FALSE(WithinUnitNorm(std::vector<float> {1.02F, 0.0F, 0.0F}.data(), 3));
}

TEST_CASE("test/cpp/dedupe prefiltered exact kNN is bit-identical to the reference stream", "[text-dedupe]") {
    constexpr size_t dim = 24, count = 700;
    TestRandom random(11);
    std::vector<std::vector<float>> vectors(count);
    for (size_t i = 0; i < count; ++i) {
        if (i % 97 == 5) continue; // no vector
        // Duplicates produce ties, which must resolve by ordinal.
        vectors[i] = i % 10 == 9 ? vectors[i - 3] : RandomUnit(random, dim);
    }
    auto beyond_unit = vectors;
    for (size_t i = 300; i < 320; ++i) for (auto &value : beyond_unit[i]) value *= 1.5F;

    constexpr size_t high_bytes = size_t(16) * 1024 * 1024;
    for (size_t k : {size_t(1), size_t(10)}) {
        const auto low_bytes = ComputeKnnWorkspaceLayout(dim, k).minimum_bytes * 8;
        REQUIRE(ComputeSymmetricKnnLayout(count, dim, k, high_bytes, 4).tile_rows > 0);
        REQUIRE(ComputeSymmetricKnnLayout(count, dim, k, low_bytes, 4).tile_rows == 0);
        for (const auto *input : {&vectors, &beyond_unit}) {
            const auto expected = ReferenceStream(*input, dim, k);
            for (size_t bytes : {low_bytes, high_bytes}) {
                for (size_t workers : {size_t(1), size_t(4), size_t(16)}) {
                    INFO("k=" << k << " bytes=" << bytes << " workers=" << workers);
                    CHECK(ExactKernelStream(*input, dim, k, bytes, workers) == expected);
                }
            }
        }
    }
    // More than the former cap of eight workers.
    CHECK(ComputeSymmetricKnnLayout(4096, dim, 10, high_bytes, 16).workers == 16);
    CHECK(ComputeSymmetricKnnLayout(100000, dim, 1, size_t(256) * 1024 * 1024, 999).workers ==
          static_cast<size_t>(MAX_TEXT_MAX_WORKERS));
}

TEST_CASE("test/cpp/dedupe ManagedFloatStore packs mixed dimensions across blocks and spills", "[text-dedupe]") {
    DuckDB db(nullptr);
    Connection con(db);
    auto &manager = BufferManager::GetBufferManager(*con.context);
    const auto make = [](size_t row) {
        std::vector<float> vector(row % 2 ? 13 : 768);
        for (size_t d = 0; d < vector.size(); ++d) vector[d] = static_cast<float>(row) + static_cast<float>(d) / 1024.0F;
        return vector;
    };
    const auto before = manager.GetUsedMemory();
    {
        ManagedFloatStore store(manager);
        CHECK(store.FloatCount() == 0);
        const auto first = make(0), second = make(1);
        CHECK(store.Append(first.data(), first.size()) == 0);
        CHECK(store.Append(second.data(), second.size()) == 768);
        CHECK(store.FloatCount() == 781);
        CHECK(store.VectorCount() == 2);
        CHECK(store.Get(0, 768) == first);
        CHECK(store.Get(768, 13) == second);
        CHECK_THROWS_AS(store.Get(768, 14), OutOfRangeException);
        CHECK_THROWS_AS(store.Get(782, 0), OutOfRangeException);
    }
    CHECK(manager.GetUsedMemory() == before);

    REQUIRE_FALSE(con.Query("SET temp_directory='" + TestCreatePath("dedupe-float-store-spill") + "'")->HasError());
    REQUIRE_FALSE(con.Query("SET memory_limit='8MB'")->HasError());
    constexpr size_t count = 8000; // 12.5 MB of floats
    ManagedFloatStore store(manager);
    std::vector<uint64_t> slots;
    for (size_t row = 0; row < count; ++row) {
        const auto vector = make(row);
        slots.push_back(store.Append(vector.data(), vector.size()));
    }
    CHECK(store.FloatCount() == count / 2 * (768 + 13));
    CHECK(manager.GetUsedSwap() > 0);
    std::vector<char> ok(4, 0);
    std::vector<std::thread> readers;
    for (size_t reader = 0; reader < ok.size(); ++reader)
        readers.emplace_back([&, reader] {
            try {
                for (size_t row = reader; row < count; row += ok.size()) {
                    const auto expected = make(row);
                    if (store.Get(slots[row], expected.size()) != expected) return;
                }
                ok[reader] = 1;
            } catch (...) {
            }
        });
    for (auto &reader : readers) reader.join();
    for (const auto value : ok) CHECK(value == 1);
}

TEST_CASE("test/cpp/dedupe PreparedRows interns repeated fuzzy field embeddings and packs by actual dimension",
          "[text-dedupe]") {
    DuckDB db(nullptr);
    Connection con(db);
    const auto make_field = [](const std::string &kind, const std::string &embedding_text) {
        text_match::PreparedRecordField field;
        field.original = field.text = field.normalized = "value";
        field.embedding_text = embedding_text;
        field.kind = kind;
        field.fuzzy = true;
        field.input_status = field.status = "ok";
        return field;
    };
    const auto make_record = [](size_t id, vector<text_match::PreparedRecordField> fields,
                                vector<text_match::RecordEmbedding> embeddings) {
        StoredRecord record;
        record.id = Value::BIGINT(static_cast<int64_t>(id));
        record.block = 0;
        record.fields = std::move(fields);
        record.embeddings = std::move(embeddings);
        return record;
    };

    // Low cardinality: five texts under two kinds are ten stored vectors.
    {
        constexpr size_t dim = 384;
        const auto vector_of = [dim](size_t kind, size_t text) {
            std::vector<float> vector(dim);
            for (size_t d = 0; d < dim; ++d) vector[d] = static_cast<float>(kind * 1000 + text * 100) + static_cast<float>(d) / 512.0F;
            return vector;
        };
        PreparedRows rows(*con.context, LogicalTypeId::BIGINT);
        for (size_t i = 0; i < 1000; ++i) {
            const auto text = "text " + std::to_string(i % 5);
            rows.Append(make_record(i, {make_field("company_name", text), make_field("free_text", text)},
                                    {{vector_of(0, i % 5), i % 3 == 0}, {vector_of(1, i % 5), i % 2 == 0}}));
        }
        CHECK(rows.StoredFieldVectorCount() == 10);
        CHECK(rows.StoredFieldFloatCount() == 10 * dim);
        PreparedRows::Reader reader(rows);
        size_t wrong = 0;
        for (size_t i = 0; i < 1000; ++i) {
            for (const auto &record : {rows.Get(i), reader.GetForScoring(i)}) {
                wrong += record.embeddings.size() != 2 || record.embeddings[0].vector != vector_of(0, i % 5) ||
                         record.embeddings[1].vector != vector_of(1, i % 5) ||
                         record.embeddings[0].truncated != (i % 3 == 0) || record.embeddings[1].truncated != (i % 2 == 0);
            }
        }
        CHECK(wrong == 0);
    }

    // Equal texts with different vectors or dimensions keep their own slots, packed tightly.
    {
        PreparedRows rows(*con.context, LogicalTypeId::BIGINT);
        const std::vector<std::vector<float>> values {std::vector<float>(1, 0.5F),   std::vector<float>(13, 0.5F),
                                                      std::vector<float>(384, 0.5F), std::vector<float>(768, 0.5F),
                                                      std::vector<float>(384, 0.25F)};
        for (size_t repeat = 0; repeat < 3; ++repeat)
            for (size_t i = 0; i < values.size(); ++i)
                rows.Append(make_record(rows.Count(), {make_field("free_text", "same")}, {{values[i], false}}));
        CHECK(rows.StoredFieldVectorCount() == values.size());
        CHECK(rows.StoredFieldFloatCount() == 1 + 13 + 384 + 768 + 384);
        for (size_t i = 0; i < rows.Count(); ++i) CHECK(rows.Get(i).embeddings[0].vector == values[i % values.size()]);
    }

    // Without an embedding text the normalized text identifies the value.
    {
        PreparedRows rows(*con.context, LogicalTypeId::BIGINT);
        const std::vector<float> value(16, 0.25F);
        auto other = make_field("free_text", "");
        other.text = "other";
        rows.Append(make_record(0, {make_field("free_text", ""), make_field("free_text", "value")},
                                {{value, false}, {value, true}}));
        CHECK(rows.StoredFieldVectorCount() == 1);
        rows.Append(make_record(1, {other}, {{value, false}}));
        CHECK(rows.StoredFieldVectorCount() == 2);
    }

    // Retrieval vectors are packed as well, but limited to the same dimension.
    PreparedRows rows(*con.context, LogicalTypeId::BIGINT);
    const std::vector<std::vector<float>> retrieval {{1.0F, 0.0F}, {}, std::vector<float>(768, 0.125F), {0.5F}};
    AppendRetrievalRows(rows, retrieval);
    for (size_t i = 0; i < retrieval.size(); ++i) CHECK(rows.GetRetrieval(i) == retrieval[i]);
    CHECK_THROWS_AS(AppendRetrievalRows(rows, {std::vector<float>(769, 0.125F)}), InternalException);
}

TEST_CASE("test/cpp/dedupe embedding LRU cache evicts by recency and isolates its options", "[text-dedupe]") {
    using text_embed::EmbeddingLRUCache;
    using text_embed::Kind;
    const auto key = [](const std::string &text, Kind kind = Kind::Passage, bool truncate = true) {
        return EmbeddingLRUCache::CacheKey {kind, truncate, text};
    };

    EmbeddingLRUCache cache(2);
    CHECK_FALSE(cache.Get(key("a")).has_value());
    cache.Put(key("a"), {{1.0F}, false});
    cache.Put(key("b"), {{2.0F}, true});
    REQUIRE(cache.Get(key("a")).has_value()); // b is now the least recently used entry
    cache.Put(key("c"), {{3.0F}, false});
    CHECK(cache.Size() == 2);
    CHECK_FALSE(cache.Get(key("b")).has_value());
    REQUIRE(cache.Get(key("a")).has_value());
    REQUIRE(cache.Get(key("c")).has_value());
    cache.Put(key("a"), {{4.0F}, true}); // an update refreshes the entry instead of adding one
    CHECK(cache.Size() == 2);
    cache.Put(key("d"), {{5.0F}, false});
    CHECK_FALSE(cache.Get(key("c")).has_value());
    REQUIRE(cache.Get(key("a")).has_value());
    CHECK(cache.Get(key("a"))->vector == std::vector<float> {4.0F});
    CHECK(cache.Get(key("a"))->truncated);

    // kind and truncate are part of the key.
    EmbeddingLRUCache options(8);
    options.Put(key("x", Kind::Passage, true), {{1.0F}, true});
    CHECK_FALSE(options.Get(key("x", Kind::Query, true)).has_value());
    CHECK_FALSE(options.Get(key("x", Kind::Passage, false)).has_value());
    options.Put(key("x", Kind::Query, true), {{2.0F}, false});
    CHECK(options.Get(key("x", Kind::Passage, true))->vector == std::vector<float> {1.0F});
    CHECK(options.Get(key("x", Kind::Query, true))->vector == std::vector<float> {2.0F});

    // Capacity zero disables the cache; lowering the capacity keeps the most recent entries.
    EmbeddingLRUCache disabled(0);
    disabled.Put(key("a"), {{1.0F}, false});
    CHECK(disabled.Size() == 0);
    CHECK_FALSE(disabled.Get(key("a")).has_value());
    options.Put(key("y"), {{3.0F}, false});
    options.SetCapacity(1);
    CHECK(options.Size() == 1);
    CHECK(options.Get(key("y")).has_value());
    options.SetCapacity(0);
    CHECK(options.Capacity() == 0);
    CHECK(options.Size() == 0);
    options.Put(key("y"), {{3.0F}, false});
    CHECK(options.Size() == 0);

    EmbeddingLRUCache shared(32);
    std::atomic<size_t> wrong {0};
    std::vector<std::thread> threads;
    for (size_t t = 0; t < 8; ++t)
        threads.emplace_back([&, t] {
            TestRandom random(t);
            for (size_t i = 0; i < 4000; ++i) {
                const auto id = static_cast<size_t>(random.Next() % 64);
                const auto name = std::to_string(id);
                if (i % 2) shared.Put(key(name), {{static_cast<float>(id)}, id % 2 == 1});
                else if (const auto hit = shared.Get(key(name)))
                    wrong += hit->vector != std::vector<float> {static_cast<float>(id)} || hit->truncated != (id % 2 == 1);
                if (t == 0 && i % 500 == 0) shared.SetCapacity(i % 1000 ? 16 : 32);
                wrong += shared.Size() > 32;
            }
        });
    for (auto &thread : threads) thread.join();
    CHECK(wrong == 0);
    CHECK(shared.Size() > 0);
}

namespace {

class TempDirectory {
    std::filesystem::path path;

public:
    TempDirectory()
        : path(std::filesystem::temp_directory_path() /
               ("anofox-text-w2-" + std::to_string(std::random_device {}()) + "-" +
                std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {
        std::filesystem::create_directories(path);
    }
    ~TempDirectory() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
    const std::filesystem::path &Path() const { return path; }
};

void WriteBytes(const std::filesystem::path &path, const std::string &bytes) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << bytes;
    if (!file.flush()) throw std::runtime_error("Cannot write test file");
}

std::string ReadBytes(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

TextArtifact ArtifactOf(const std::string &name, const std::string &bytes) {
    unsigned char digest[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char *>(bytes.data()), bytes.size(), digest);
    const char *hex = "0123456789abcdef";
    std::string sha256;
    for (const auto byte : digest) {
        sha256 += hex[byte >> 4];
        sha256 += hex[byte & 15];
    }
    return {name, sha256, bytes.size()};
}

std::string ProtoBytes(unsigned field, const std::string &value) {
    std::string result(1, static_cast<char>((field << 3) | 2));
    size_t size = value.size();
    do {
        result.push_back(static_cast<char>((size & 127) | (size > 127 ? 128 : 0)));
        size >>= 7;
    } while (size);
    return result + value;
}

// scores = Identity(input_ids): a real executor pool without learned weights.
struct IdentityFixture {
    TempDirectory directory;
    std::string graph, mapping = R"({"format_version":2,"initializers":{}})", weights;
    std::filesystem::path path;
    IdentityFixture() : path(directory.Path() / "identity.safetensors") {
        const std::string header = R"({"__metadata__":{"format":"text-test-v2"}})";
        for (size_t i = 0; i < 8; ++i) weights.push_back(static_cast<char>((uint64_t(header.size()) >> (8 * i)) & 255));
        weights += header;
        WriteBytes(path, weights);
        const auto node = ProtoBytes(1, "input_ids") + ProtoBytes(2, "scores") + ProtoBytes(4, "Identity");
        graph = ProtoBytes(7, ProtoBytes(1, node) + ProtoBytes(11, ProtoBytes(1, "input_ids")) +
                                  ProtoBytes(12, ProtoBytes(1, "scores")));
    }
    TextModelResources Resources() const {
        return {graph.data(), graph.size(), mapping.data(), mapping.size(), "text-test-v2", 512, false};
    }
};

} // namespace

TEST_CASE("test/cpp/dedupe text pool keeps several submitted batches in flight", "[text-dedupe]") {
    IdentityFixture fixture;
    DuckDB db(nullptr);
    Connection con(db);
    REQUIRE_FALSE(con.Query("SET threads=4")->HasError());
    TextInterruptScope scope(con.context.get());
    TextGgmlModel model("submit-fixture", fixture.path.string(), fixture.Resources());
    CHECK(model.PoolSlotCount() >= 1);
    const TextOutputSpec output {"scores", {-1, -2}};
    const auto submit = [&](int64_t id) { return model.SubmitBatch({id, id + 1}, {2}, 2, false, output, nullptr, false); };

    std::vector<TextGgmlModel::PendingBatch> pending;
    for (int64_t id = 1; id <= 8; ++id) pending.push_back(submit(id * 10));
    for (size_t i = 0; i < pending.size(); ++i) {
        const auto base = static_cast<float>((i + 1) * 10);
        CHECK(pending[i].Get() == std::vector<float> {base, base + 1});
    }
    CHECK_THROWS_AS(pending[0].Get(), std::logic_error);

    // Uncollected batches are dropped without blocking the pool.
    for (int64_t id = 1; id <= 32; ++id) submit(id);
    CHECK(submit(500).Get() == std::vector<float> {500.0F, 501.0F});

    // An interrupted caller stops collecting; other callers are unaffected.
    auto abandoned = submit(600);
    {
        Connection interrupted(db);
        TextInterruptScope interrupted_scope(interrupted.context.get());
        interrupted.context->Interrupt();
        CHECK_THROWS_AS(abandoned.Get(), InterruptException);
        CHECK_THROWS_AS(submit(601), InterruptException);
    }
    CHECK(submit(700).Get() == std::vector<float> {700.0F, 701.0F});
}

TEST_CASE("test/cpp/dedupe interruptible locks wake up immediately and honor interrupts", "[text-dedupe]") {
    using Clock = std::chrono::steady_clock;
    const auto pause = [](int milliseconds) { std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds)); };

    // The best of several rounds is robust on a busy machine, yet far below the 25 ms wait slice.
    auto fastest = Clock::duration::max();
    for (int round = 0; round < 10; ++round) {
        InterruptibleMutex mutex;
        auto guard = mutex.Lock();
        std::atomic<bool> waiting {false};
        Clock::time_point acquired;
        std::thread waiter([&] {
            waiting = true;
            const auto lock = mutex.Lock();
            acquired = Clock::now();
        });
        while (!waiting) std::this_thread::yield();
        pause(3); // releases early in a wait slice, so that only a notification can be fast
        const auto released = Clock::now();
        guard.Release();
        waiter.join();
        fastest = (std::min)(fastest, acquired - released);
    }
    CHECK(fastest < std::chrono::milliseconds(10));

    // Three permits admit three holders; the fourth waits for a release.
    InterruptibleSemaphore semaphore(3);
    CHECK(semaphore.Capacity() == 3);
    std::vector<InterruptibleSemaphore::Permit> held;
    for (int i = 0; i < 3; ++i) held.push_back(semaphore.Acquire());
    std::atomic<bool> fourth {false};
    std::thread waiter([&] {
        const auto permit = semaphore.Acquire();
        fourth = true;
    });
    pause(60);
    CHECK_FALSE(fourth);
    held.pop_back();
    waiter.join();
    CHECK(fourth);

    // Interrupting the waiting query ends its wait although no permit is released.
    held.push_back(semaphore.Acquire());
    DuckDB db(nullptr);
    Connection con(db);
    std::atomic<bool> started {false}, interrupted {false};
    Clock::time_point stopped;
    std::thread cancelled([&] {
        TextInterruptScope scope(con.context.get());
        started = true;
        try {
            const auto permit = semaphore.Acquire();
        } catch (const InterruptException &) {
            interrupted = true;
        }
        stopped = Clock::now();
    });
    while (!started) std::this_thread::yield();
    pause(10);
    const auto requested = Clock::now();
    con.context->Interrupt();
    // Unblock the thread even if the interrupt is ignored, so that the test fails instead of hanging.
    for (int i = 0; i < 200 && !interrupted; ++i) pause(10);
    held.clear();
    cancelled.join();
    CHECK(interrupted);
    CHECK(stopped - requested < std::chrono::seconds(1));

    // The interrupted waiter took no permit with it.
    std::atomic<int> active {0}, peak {0};
    std::vector<std::thread> workers;
    for (int i = 0; i < 12; ++i)
        workers.emplace_back([&] {
            const auto permit = semaphore.Acquire();
            const int now = ++active;
            int seen = peak;
            while (seen < now && !peak.compare_exchange_weak(seen, now)) {}
            for (int wait = 0; wait < 200 && peak < 3; ++wait) std::this_thread::sleep_for(std::chrono::milliseconds(5));
            --active;
        });
    for (auto &worker : workers) worker.join();
    CHECK(peak == 3);
}

TEST_CASE("test/cpp/dedupe text worker limit is a validated setting", "[text-dedupe]") {
    for (int workers : {1, 8, 16, 64}) {
        INFO("workers=" << workers);
        CHECK(TextPoolSlots(64, true, workers) == workers);
        CHECK(TextPoolSlots(4, true, workers) == (std::min)(4, workers));
        CHECK(TextPoolSlots(1, true, workers) == 1);
    }
    CHECK(TextPoolSlots(64, true) == DEFAULT_TEXT_MAX_WORKERS);
    CHECK(TextPoolSlots(64, true, 0) == 1);
    CHECK(TextPoolSlots(128, true, 999) == MAX_TEXT_MAX_WORKERS);
    CHECK(TextPoolSlots(64, false, 16) == 8); // two threads per executor, so half the executors

    DuckDB db(nullptr);
    ExtensionLoader loader(*db.instance, "text_max_workers_test");
    text_embed::RegisterEmbedOptions(loader);
    Connection con(db);
    const auto set = [&](const std::string &value) {
        return !con.Query("SET anofox_tab_text_max_workers = " + value)->HasError();
    };
    CHECK(TextMaxWorkers(con.context.get()) == 8);
    for (int workers : {1, 16, 64}) {
        CHECK(set(std::to_string(workers)));
        CHECK(TextMaxWorkers(con.context.get()) == workers);
    }
    for (const auto *invalid : {"0", "-1", "65", "NULL"}) {
        INFO("value=" << invalid);
        CHECK_FALSE(set(invalid));
        CHECK(TextMaxWorkers(con.context.get()) == 64);
    }
    // Without an explicit context the innermost scope supplies the setting.
    CHECK(TextMaxWorkers() == DEFAULT_TEXT_MAX_WORKERS);
    {
        TextInterruptScope scope(con.context.get());
        CHECK(TextMaxWorkers() == 64);
    }
    REQUIRE_FALSE(con.Query("RESET anofox_tab_text_max_workers")->HasError());
    CHECK(TextMaxWorkers(con.context.get()) == 8);
}

TEST_CASE("test/cpp/dedupe model downloads fail closed and keep the existing file on failure", "[text-dedupe]") {
    TempDirectory directory;
    auto model = GetTextModels().front();
    model.files = {ArtifactOf("payload", "abc")};
    const auto &artifact = model.files.front();
    const auto mirror = directory.Path() / "mirror", dest = directory.Path() / "dest";
    const auto source = mirror / model.name / "payload", target = dest / "payload";
    const auto base = "file://" + mirror.string(), url = "file://" + source.string();
    WriteBytes(source, "abc");
    std::filesystem::create_directories(dest);

    // An explicit null context without a scope cannot prove external access, not even for file://.
    REQUIRE(TextInterruptScope::Context() == nullptr);
    CHECK_THROWS_AS(DownloadToFileAtomic(nullptr, url, target.string(), artifact), PermissionException);
    CHECK_THROWS_AS(DownloadTextModel(nullptr, model, dest, base), PermissionException);
    CHECK_FALSE(std::filesystem::exists(target));

    // An explicit context is checked without any scope.
    {
        DuckDB db(nullptr);
        Connection con(db);
        REQUIRE_FALSE(con.Query("SET enable_external_access = false")->HasError());
        REQUIRE(TextInterruptScope::Context() == nullptr);
        CHECK_THROWS_AS(DownloadToFileAtomic(con.context.get(), url, target.string(), artifact), PermissionException);
        CHECK_THROWS_AS(DownloadTextModel(con.context.get(), model, dest, base), PermissionException);
        CHECK_FALSE(std::filesystem::exists(target));
    }

    DuckDB db(nullptr);
    Connection con(db);
    WriteBytes(target, "bad");
    const auto only_the_corrupt_file = [&] {
        const auto entries = std::distance(std::filesystem::directory_iterator(dest), std::filesystem::directory_iterator());
        return entries == 1 && ReadBytes(target) == "bad";
    };
    WriteBytes(source, "xyz"); // right size, wrong content
    CHECK_THAT(DownloadTextModel(con.context.get(), model, dest, base), Catch::Matchers::Contains("SHA256 mismatch"));
    CHECK(only_the_corrupt_file());
    std::filesystem::remove(source);
    CHECK_FALSE(DownloadTextModel(con.context.get(), model, dest, base).empty());
    CHECK(only_the_corrupt_file());
    WriteBytes(source, "abc");
    CHECK(DownloadTextModel(con.context.get(), model, dest, base).empty());
    CHECK(ReadBytes(target) == "abc");
}

TEST_CASE("test/cpp/dedupe mapped weights are verified before use", "[text-dedupe]") {
    IdentityFixture fixture;
    const auto expected = ArtifactOf("identity.safetensors", fixture.weights);
    const auto run = [&] {
        TextGgmlModel model("verified-fixture", fixture.path.string(), fixture.Resources(), {}, &expected);
        return model.RunBatch({3, 4}, {2}, 2, false, {"scores", {-1, -2}});
    };
    CHECK(run() == std::vector<float> {3.0F, 4.0F});

    auto tampered = fixture.weights;
    tampered.back() = static_cast<char>(tampered.back() ^ 1);
    WriteBytes(fixture.path, tampered);
    CHECK_THROWS_AS(run(), TextArtifactError);
    CHECK_THROWS_WITH(run(), Catch::Matchers::Contains("SHA256 mismatch"));

    WriteBytes(fixture.path, fixture.weights.substr(0, fixture.weights.size() - 1));
    CHECK_THROWS_AS(run(), TextArtifactError);
    CHECK_THROWS_WITH(run(), Catch::Matchers::Contains("Size mismatch"));
    WriteBytes(fixture.path, "");
    CHECK_THROWS_AS(run(), TextArtifactError);

    WriteBytes(fixture.path, fixture.weights);
    CHECK(run() == std::vector<float> {3.0F, 4.0F});
}
