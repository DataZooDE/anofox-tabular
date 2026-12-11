#include "catch.hpp"
#if __has_include("anofox_text_runtime.hpp")
#include "anofox_text_runtime.hpp"
using namespace duckdb::anofox;

TEST_CASE("test/cpp/text_registry", "[text-runtime]") {
    const auto &models = GetTextModels();
    REQUIRE(models.size() == 3);
    for (const auto &model : models) {
        CAPTURE(model.name);
        REQUIRE(model.task == "ner");
        REQUIRE(model.revision == "bb5d15af973cc2870c71599b4ef86c03543bb6af");
        REQUIRE(model.format == "2");
        REQUIRE(model.files.size() == 3);
        for (const auto &file : model.files) {
            REQUIRE(file.sha256.size() == 64);
            REQUIRE(file.size > 0);
        }
        REQUIRE(TextModelDir(model).parent_path().filename() == model.name);
    }
    auto other = models.front();
    other.task = "embed";
    REQUIRE(TextModelDir(other).parent_path().parent_path().filename() == "text");
    REQUIRE(FindTextModel("unknown") == nullptr);
}

TEST_CASE("test/cpp/text_output_spec", "[text-runtime]") {
    TextOutputSpec ner {"logits", {-1, -2, 9}};
    REQUIRE(ner.Resolve(4, 32) == std::vector<int64_t>{4, 32, 9});
    REQUIRE(ner.ElementsPerRow(32) == 288);
    TextOutputSpec embedding {"sentence_embedding", {-1, 384}};
    REQUIRE(embedding.Resolve(4, 32) == std::vector<int64_t>{4, 384});
    REQUIRE(embedding.ElementsPerRow(32) == 384);
    TextOutputSpec scores {"scores", {-1, 1}};
    REQUIRE(scores.ElementsPerRow(32) == 1);
    REQUIRE_THROWS((TextOutputSpec{"", {-1, 9}}.Resolve(1, 2)));
    REQUIRE_THROWS((TextOutputSpec{"x", {2, -1}}.Resolve(1, 2)));
    REQUIRE_THROWS((TextOutputSpec{"x", {-1, 0}}.Resolve(1, 2)));
}

#include "anofox_ner.hpp"
#include "ner_bundled_resources.hpp"
#include "duckdb.hpp"
#include <cstdlib>

TEST_CASE("Shared text pool uses configured output name and shape", "[.][text-pool]") {
    const auto assets = std::getenv("ANOFOX_TEST_NER_MODEL_DIR");
    REQUIRE(assets);
    duckdb::DuckDB db(nullptr);
    duckdb::Connection connection(db);
    REQUIRE(!connection.Query("SET threads=4")->HasError());
    TextInterruptScope scope(connection.context.get());
    const auto graph = NERGetBundledResource("distilbert-en/graph.onnx");
    const auto map = NERGetBundledResource("distilbert-en/tensor_map.json");
    // Rename the real graph output without changing the model or any operator.
    std::string renamed(graph.data, graph.size);
    size_t pos = 0;
    while ((pos = renamed.find("logits", pos)) != std::string::npos) {
        renamed.replace(pos, 6, "scores");
        pos += 6;
    }
    TextModelResources resources {renamed.data(), renamed.size(), map.data, map.size, "anofox-ner-weights-v2", 256};
    TextGgmlModel model("distilbert-en",
        (std::filesystem::path(assets) / "distilbert-en/model.q8_0.safetensors").string(), resources);
    WordPieceTokenizer tokenizer;
    REQUIRE(tokenizer.Load((std::filesystem::path(assets) / "distilbert-en/vocab.txt").string()));
    auto ids = tokenizer.Encode("John Smith works at Microsoft in Seattle.").ids;
    TextOutputSpec spec {"scores", {-1, -2, 9}};
    const auto expected = model.RunBatch(ids, {ids.size()}, ids.size(), false, spec);
    REQUIRE(expected.size() == ids.size() * 9);
    REQUIRE_THROWS(model.RunBatch(ids, {ids.size()}, ids.size(), false, {"logits", {-1, -2, 9}}));
    REQUIRE_THROWS(model.RunBatch(ids, {ids.size()}, ids.size(), false, {"scores", {-1, 9}}));
    REQUIRE(model.RunBatch(ids, {ids.size()}, ids.size(), false, spec) == expected);
    REQUIRE(model.ExecutionThreadCount() <= TextInterruptScope::ThreadBudget());
}

#include <fstream>
#include <chrono>
#include <random>
#include <future>

namespace {
// Minimal ONNX protobuf fixture: scores = Identity(input_ids), no learned
// weights. This tests the real Fork pool with a rank-2 non-NER output offline.
std::string ProtoBytes(unsigned field, const std::string &value) {
    std::string result(1, static_cast<char>((field << 3) | 2));
    size_t size = value.size();
    do {
        result.push_back(static_cast<char>((size & 127) | (size > 127 ? 128 : 0)));
        size >>= 7;
    } while (size);
    return result + value;
}
struct IdentityFixture {
    std::filesystem::path path;
    std::string graph, mapping = R"({"format_version":2,"initializers":{}})";
    IdentityFixture() {
        path = std::filesystem::temp_directory_path() / ("anofox-text-pool-" +
            std::to_string(std::random_device{}()) + "-" +
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".safetensors");
        const std::string header = R"({"__metadata__":{"format":"text-test-v2"}})";
        std::ofstream file(path, std::ios::binary);
        for (size_t i = 0; i < 8; ++i) file.put(static_cast<char>((uint64_t(header.size()) >> (8 * i)) & 255));
        file << header;
        if (!file) throw std::runtime_error("Cannot write text pool fixture");
        const auto node = ProtoBytes(1, "input_ids") + ProtoBytes(2, "scores") + ProtoBytes(4, "Identity");
        graph = ProtoBytes(7, ProtoBytes(1, node) + ProtoBytes(11, ProtoBytes(1, "input_ids")) +
                             ProtoBytes(12, ProtoBytes(1, "scores")));
    }
    ~IdentityFixture() { std::error_code ec; std::filesystem::remove(path, ec); }
};
}

TEST_CASE("test/cpp/text_pool_rank_two", "[text-runtime]") {
    IdentityFixture fixture;
    duckdb::DuckDB db(nullptr);
    duckdb::Connection connection(db);
    TextInterruptScope scope(connection.context.get());
    TextModelResources resources {fixture.graph.data(), fixture.graph.size(), fixture.mapping.data(),
                                  fixture.mapping.size(), "text-test-v2", 512};
    TextGgmlModel model("identity-fixture", fixture.path.string(), resources);
    TextOutputSpec spec {"scores", {-1, -2}};
    const std::vector<int64_t> ids {1, 2, 3, 4, 5, 6};
    for (int threads : {1, 4, 16, 1}) {
        REQUIRE(!connection.Query("SET threads=" + std::to_string(threads))->HasError());
        REQUIRE(model.RunBatch(ids, {3, 3}, 3, false, spec) == std::vector<float>{1, 2, 3, 4, 5, 6});
        REQUIRE(model.ExecutionThreadCount() <= TextInterruptScope::ThreadBudget());
    }
    REQUIRE(model.RunBatch({7, 8}, {1, 1}, 1, false, {"scores", {-1, 1}}) == std::vector<float>{7, 8});
    REQUIRE_THROWS(model.RunBatch(ids, {3, 3}, 3, false, {"scores", {-1, -2, 9}}));
    REQUIRE_THROWS(model.RunBatch(ids, {3, 3}, 3, false, {"missing", {-1, -2}}));
    REQUIRE(model.RunBatch(ids, {3, 3}, 3, false, spec) == std::vector<float>{1, 2, 3, 4, 5, 6});
}

TEST_CASE("test/cpp/text_pool_temporary_specs", "[text-runtime][text-spec-lifetime]") {
    IdentityFixture fixture;
    duckdb::DuckDB db(nullptr);
    duckdb::Connection connection(db);
    REQUIRE(!connection.Query("SET threads=4")->HasError());
    TextInterruptScope scope(connection.context.get());
    TextModelResources resources {fixture.graph.data(), fixture.graph.size(), fixture.mapping.data(),
                                  fixture.mapping.size(), "text-test-v2", 512};
    TextGgmlModel model("identity-fixture", fixture.path.string(), resources);
    // Coalescing workers can retain a candidate job while another worker
    // completes it. Temporary specs must remain owned until all such readers
    // release that job, including after its caller's RunBatch has returned.
    std::vector<std::future<bool>> callers;
    for (size_t worker = 0; worker < 8; ++worker) {
        callers.push_back(std::async(std::launch::async, [&, worker] {
            TextInterruptScope callerScope(connection.context.get());
            for (size_t i = 0; i < 128; ++i) {
                const auto id = static_cast<int64_t>(1 + worker * 128 + i);
                const auto output = model.RunBatch({id}, {1}, 1, false, {"scores", {-1, -2}});
                if (output != std::vector<float>{static_cast<float>(id)}) return false;
            }
            return true;
        }));
    }
    for (auto &caller : callers) REQUIRE(caller.get());
}

#else
TEST_CASE("test/cpp/text_runtime_missing", "[text-runtime]") {
    FAIL("Shared text registry and output-spec runtime API is missing");
}
#endif
