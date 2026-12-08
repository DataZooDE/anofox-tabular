#include "catch.hpp"
#include "anofox_ner.hpp"

#include <array>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <thread>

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
