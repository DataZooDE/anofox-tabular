#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace duckdb {
namespace anofox {

// Owns mapped/shared weights, an immutable graph and a bounded executor pool.
// Hidden implementation keeps adapter headers out of the tokenizer/cache API.
class TextGgmlModel;
class NERGgmlModel {
public:
    NERGgmlModel(const std::string &model, const std::string &weights,
                 std::function<void(size_t)> recordBatch = {});
    ~NERGgmlModel();
    NERGgmlModel(const NERGgmlModel &) = delete;
    NERGgmlModel &operator=(const NERGgmlModel &) = delete;
    std::vector<float> Run(const std::vector<int64_t> &ids, bool tokenTypes, size_t labels);
    // Row-major [B,T], including right padding; lengths include CLS/SEP.
    std::vector<float> RunBatch(const std::vector<int64_t> &ids, const std::vector<size_t> &lengths,
                               size_t tokens, bool tokenTypes, size_t labels);
    // Internal diagnostics: total configured threads across native executors.
    int ExecutionThreadCount() const;
    int PeakExecutionThreadCount() const;
    size_t CompileCount() const;
private:
    std::unique_ptr<TextGgmlModel> impl_;
};

} // namespace anofox
} // namespace duckdb
