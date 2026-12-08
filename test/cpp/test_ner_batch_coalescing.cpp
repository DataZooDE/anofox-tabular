#include "catch.hpp"
#include "anofox_ner.hpp"
#include "anofox_ner_ggml.hpp"
#include "duckdb.hpp"

#include <array>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <thread>
#include <cstdlib>
#include <filesystem>

TEST_CASE("NER native threads respect the DuckDB thread budget", "[.][ner][ner-budget]") {
    const auto assets = std::getenv("ANOFOX_TEST_NER_MODEL_DIR");
    REQUIRE(assets);
    duckdb::DuckDB database(nullptr);
    duckdb::Connection connection(database);
    REQUIRE(!connection.Query("SET threads=1")->HasError());
    duckdb::anofox::NERInterruptScope scope(connection.context.get());
    duckdb::anofox::NERGgmlModel model("distilbert-en",
        (std::filesystem::path(assets) / "distilbert-en/model.q8_0.safetensors").string());
    REQUIRE(model.ExecutionThreadCount() == 1);
    std::vector<int64_t> ids(32 * 32, 0);
    for (size_t row = 0; row < 32; ++row) {
        ids[row * 32] = 101;
        ids[row * 32 + 1] = 102;
    }
    for (int threads : {1, 2, 8, 32, 1}) {
        REQUIRE(!connection.Query("SET threads=" + std::to_string(threads))->HasError());
        const auto output = model.RunBatch(ids, std::vector<size_t>(32, 2), 32, false, 9);
        REQUIRE(output.size() == 32 * 32 * 9);
        REQUIRE(model.ExecutionThreadCount() <= duckdb::anofox::NERInterruptScope::ThreadBudget());
        REQUIRE(model.PeakExecutionThreadCount() <= model.ExecutionThreadCount());
        REQUIRE(model.PeakExecutionThreadCount() >= 1);
        if (threads == 1) REQUIRE(model.ExecutionThreadCount() == 1);
    }
    ids[0] = -1;
    REQUIRE_THROWS_AS(model.RunBatch(ids, std::vector<size_t>(32, 2), 32, false, 9), std::runtime_error);
    ids[0] = 101;
    REQUIRE(model.RunBatch(ids, std::vector<size_t>(32, 2), 32, false, 9).size() == 32 * 32 * 9);
}

TEST_CASE("NER rebinds distinct inputs to one compiled shape", "[.][ner][ner-shape-cache]") {
    duckdb::DuckDB database(nullptr);
    duckdb::Connection connection(database);
    REQUIRE(!connection.Query("SET threads=1")->HasError());
    duckdb::anofox::NERInterruptScope scope(connection.context.get());
    const auto assets = std::getenv("ANOFOX_TEST_NER_MODEL_DIR");
    REQUIRE(assets);
    const auto directory = std::filesystem::path(assets) / "distilbert-en";
    duckdb::anofox::WordPieceTokenizer tokenizer;
    REQUIRE(tokenizer.Load((directory / "vocab.txt").string()));
    auto a = tokenizer.Encode("John Smith works at Microsoft in Seattle.").ids;
    auto b = tokenizer.Encode("Angela Merkel visited Berlin.").ids;
    const auto aLength = a.size(), bLength = b.size();
    a.resize(32, tokenizer.PaddingTokenId());
    b.resize(32, tokenizer.PaddingTokenId());
    const auto weights = (directory / "model.q8_0.safetensors").string();
    duckdb::anofox::NERGgmlModel model("distilbert-en", weights);
    const auto first = model.RunBatch(a, {aLength}, 32, false, 9);
    const auto second = model.RunBatch(b, {bLength}, 32, false, 9);
    const auto again = model.RunBatch(a, {aLength}, 32, false, 9);
    duckdb::anofox::NERGgmlModel fresh("distilbert-en", weights);
    const auto expected = fresh.RunBatch(b, {bLength}, 32, false, 9);
    REQUIRE(first != second);
    REQUIRE(first == again);
    REQUIRE(second == expected);
    REQUIRE(model.CompileCount() == 1);
}

// Explicit opt-in: needs the default bert-multi assets in the ordinary cache.
// Hidden from normal runs, like the real-model pytest throughput gate.
TEST_CASE("Concurrent NER callers combine small batches", "[.][ner][ner-scaling]") {
    auto &manager = duckdb::anofox::NERModelManager::Instance();
    manager.SetAutoDownload(false);
    manager.RequireModel();
    manager.SetCacheCapacity(0);
    REQUIRE(manager.GetStatus() == duckdb::anofox::NERStatus::LOADED);
    // Run this hidden test in a fresh process: the status counter is lifetime-wide.
    REQUIRE(manager.GetStatusSnapshot().max_batch_size <= 1);

    constexpr size_t WORKERS = 8;
    constexpr size_t TEXTS_PER_CALL = 4;
    std::mutex mutex;
    std::condition_variable changed;
    size_t ready = 0;
    bool start = false;
    std::array<std::exception_ptr, WORKERS> errors;
    std::array<bool, WORKERS> valid {};
    std::array<std::vector<std::string>, WORKERS> inputs;
    for (size_t worker = 0; worker < WORKERS; ++worker) {
        for (size_t row = 0; row < TEXTS_PER_CALL; ++row) {
            inputs[worker].push_back("John Smith works at Microsoft in Seattle. Record " +
                                    std::to_string(worker) + " " + std::to_string(row) + ".");
        }
    }
    std::vector<std::thread> workers;
    for (size_t worker = 0; worker < WORKERS; ++worker) {
        workers.emplace_back([&, worker] {
            try {
                {
                    std::unique_lock<std::mutex> lock(mutex);
                    ++ready;
                    changed.notify_all();
                    changed.wait(lock, [&] { return start; });
                }
                valid[worker] = true;
                // Several rounds keep independent callers available without a
                // timing assertion. Every input fits one model window; no
                // individual caller can legitimately produce a batch above 4.
                for (size_t round = 0; round < 8; ++round) {
                    const auto results = manager.ExtractEntitiesBatch(inputs[worker]);
                    valid[worker] = valid[worker] && results.size() == TEXTS_PER_CALL;
                    for (const auto &entities : results) valid[worker] = valid[worker] && !entities.empty();
                }
            } catch (...) {
                errors[worker] = std::current_exception();
            }
        });
    }
    {
        std::unique_lock<std::mutex> lock(mutex);
        changed.wait(lock, [&] { return ready == WORKERS; });
        start = true;
    }
    changed.notify_all();
    for (auto &worker : workers) worker.join();
    for (size_t worker = 0; worker < WORKERS; ++worker) {
        if (errors[worker]) std::rethrow_exception(errors[worker]);
        REQUIRE(valid[worker]);
    }
    const auto maximum = manager.GetStatusSnapshot().max_batch_size;
    INFO("Eight callers each supply four single-window texts; larger native batches require cross-caller coalescing");
    REQUIRE(maximum > TEXTS_PER_CALL);
    REQUIRE(maximum <= 32);
}
