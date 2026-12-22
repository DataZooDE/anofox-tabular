#include "catch.hpp"
#include "duckdb.hpp"
#include "test_helpers.hpp"
#include "anofox_text_catalogue_score.hpp"
#include "anofox_text_dedupe_kernel.hpp"
#include "anofox_text_dedupe_rows.hpp"
#include "anofox_text_dedupe_candidates.hpp"
#include "duckdb/storage/buffer_manager.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <stdexcept>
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

TEST_CASE("test/cpp/dedupe PreparedRows stores field embeddings in ManagedAppendArray without BLOB encoding",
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

    std::vector<float> vec768(768);
    for (size_t d = 0; d < 768; ++d) vec768[d] = static_cast<float>(d % 23) * 0.03125F - 0.25F;
    const std::vector<float> vec13 {0.1F, -0.2F, 0.3F, -0.4F, 0.5F, -0.6F, 0.7F, -0.8F, 0.9F, -1.0F, 0.25F, -0.125F, 0.0625F};
    const std::vector<float> vec1 {-0.75F};

    auto &manager = BufferManager::GetBufferManager(*con.context);
    constexpr size_t total_rows = 1200;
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
            {vec768, true},
            {vec1, false},
        };
        store.Append(row);
    }
    CHECK(manager.GetUsedSwap() > 0);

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
            CHECK(rec->embeddings[3].vector == vec768);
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
    //    explicit DuckIR/Vss throw and Auto falls back to Exact AVX2 on > 2048 rows.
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
