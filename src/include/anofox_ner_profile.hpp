#pragma once

#include <chrono>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <string>
#include <thread>

namespace duckdb {
namespace anofox {

// Developer-only diagnostics, read once per process. No input text or tokens
// are logged. Keep this off for throughput gates: stderr I/O perturbs timing.
inline bool NERProfileEnabled() {
    static const bool enabled = [] {
        const auto value = std::getenv("ANOFOX_NER_PROFILE");
        return value && std::string(value) == "1";
    }();
    return enabled;
}

inline int64_t NERProfileMicros() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

inline size_t NERProfileWorker() {
    return std::hash<std::thread::id>{}(std::this_thread::get_id());
}

class NERTokenizationProfile {
public:
    NERTokenizationProfile() : start_(NERProfileEnabled() ? NERProfileMicros() : 0) {}
    ~NERTokenizationProfile() {
        if (NERProfileEnabled()) {
            const auto end = NERProfileMicros();
            std::fprintf(stderr, "anofox_ner_profile {\"event\":\"tokenize\",\"worker\":%zu,"
                                 "\"start_us\":%lld,\"elapsed_us\":%lld}\n",
                         NERProfileWorker(), static_cast<long long>(start_), static_cast<long long>(end - start_));
        }
    }
private:
    int64_t start_;
};

} // namespace anofox
} // namespace duckdb
