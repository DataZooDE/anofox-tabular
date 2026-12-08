#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace duckdb {
namespace anofox {

// Owns the mapped weights, immutable graph and one serialized ggml executor.
// Hidden implementation keeps adapter headers out of the tokenizer/cache API.
class NERGgmlModel {
public:
    NERGgmlModel(const std::string &model, const std::string &weights);
    ~NERGgmlModel();
    NERGgmlModel(const NERGgmlModel &) = delete;
    NERGgmlModel &operator=(const NERGgmlModel &) = delete;
    std::vector<float> Run(const std::vector<int64_t> &ids, bool tokenTypes, size_t labels);
    // Row-major [B,T], including right padding; lengths include CLS/SEP.
    std::vector<float> RunBatch(const std::vector<int64_t> &ids, const std::vector<size_t> &lengths,
                               size_t tokens, bool tokenTypes, size_t labels);
    // Internal diagnostics: the thread count passed to the native executor.
    int ExecutionThreadCount() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace anofox
} // namespace duckdb
