#include "anofox_ner_ggml.hpp"
#include "anofox_ner.hpp"
#include "anofox_text_runtime.hpp"
#include "ner_bundled_resources.hpp"

namespace duckdb {
namespace anofox {

NERGgmlModel::NERGgmlModel(const std::string &model, const std::string &weights,
                           std::function<void(size_t)> recordBatch) {
    const auto graph = NERGetBundledResource(model + "/graph.onnx");
    const auto mapping = NERGetBundledResource(model + "/tensor_map.json");
    if (!graph.data || !mapping.data) throw std::runtime_error("Missing embedded NER resources: " + model);
    TextModelResources resources {graph.data, graph.size, mapping.data, mapping.size,
                                  "anofox-ner-weights-v2", NER_WINDOW_TOKENS};
    impl_ = std::make_unique<TextGgmlModel>(model, weights, resources, std::move(recordBatch));
}
NERGgmlModel::~NERGgmlModel() = default;

int NERGgmlModel::ExecutionThreadCount() const { return impl_->ExecutionThreadCount(); }
int NERGgmlModel::PeakExecutionThreadCount() const { return impl_->PeakExecutionThreadCount(); }
size_t NERGgmlModel::CompileCount() const { return impl_->CompileCount(); }

std::vector<float> NERGgmlModel::Run(const std::vector<int64_t> &ids, bool tokenTypes, size_t labels) {
    return RunBatch(ids, {ids.size()}, ids.size(), tokenTypes, labels);
}
std::vector<float> NERGgmlModel::RunBatch(const std::vector<int64_t> &ids, const std::vector<size_t> &lengths,
                                         size_t tokens, bool tokenTypes, size_t labels) {
    NERInterruptScope::Check();
    const size_t batch = lengths.size();
    if (batch == 0 || batch > 32 || tokens < 2 || tokens > NER_WINDOW_TOKENS || labels == 0 ||
        ids.size() != batch * tokens) throw std::runtime_error("Invalid ggml NER batch dimensions");
    for (auto length : lengths) {
        if (length < 2 || length > tokens) throw std::runtime_error("Invalid ggml NER sequence length");
    }
    // NER is single-sequence; pair adapters supply their own segment IDs.
    const std::vector<int64_t> segments(tokenTypes ? ids.size() : 0, 0);
    return impl_->RunBatch(ids, lengths, tokens, tokenTypes, {"logits", {-1, -2, static_cast<int64_t>(labels)}},
                           tokenTypes ? &segments : nullptr);
}
} // namespace anofox
} // namespace duckdb
