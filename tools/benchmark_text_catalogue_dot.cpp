// Standalone kernel probe (no model/data access):
// c++ -O3 -std=c++17 -march=x86-64-v3 -fno-fast-math -ffp-contract=off \
//     -Isrc/include tools/benchmark_text_catalogue_dot.cpp -o /tmp/catalogue-dot
// taskset -c 0 /tmp/catalogue-dot
#include "anofox_text_catalogue_score.hpp"
#include <chrono>
#include <cstdio>
#include <random>
#include <vector>

#if defined(_MSC_VER)
#define NOINLINE __declspec(noinline)
#else
#define NOINLINE __attribute__((noinline))
#endif
NOINLINE double Sequential(const float *a, const float *b) {
    double sum = 0;
    for (size_t i = 0; i < 768; ++i) {
        volatile double product = double(a[i]) * b[i];
        sum += product;
    }
    return sum;
}
NOINLINE double FixedLanes(const float *a, const float *b) {
    return duckdb::anofox::CatalogueDotScore(a, b, 768);
}
int main() {
    std::vector<float> a(768 * 1000), b(a.size());
    std::mt19937 random(42);
    for (auto &value : a) value = float(int(random() % 1000) - 500) / 10000;
    for (auto &value : b) value = float(int(random() % 1000) - 500) / 10000;
    for (auto function : {Sequential, FixedLanes}) {
        double checksum = 0;
        auto start = std::chrono::steady_clock::now();
        for (size_t i = 0; i < 2000000; ++i)
            checksum += function(a.data() + (i % 1000) * 768, b.data() + ((i / 1000) % 1000) * 768);
        std::printf("{\"kernel\":\"%s\",\"pairs\":2000000,\"dimension\":768,\"seconds\":%.6f,\"checksum\":%.12f}\n",
                    function == Sequential ? "sequential" : "fixed-eight-lane",
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(), checksum);
    }
}
