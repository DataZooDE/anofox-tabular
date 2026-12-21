#pragma once
#include "anofox_tokenizer_unigram.hpp"
#include <array>
#include "anofox_text_runtime.hpp"
#include <optional>

namespace duckdb {
namespace anofox {
namespace text_embed {
constexpr size_t DIMENSION = 384; // E5 mean-pooling helper default; SQL dimensions come from ModelSpec.
constexpr size_t MAX_TOKENS = 512;
constexpr size_t MAX_INPUT_BYTES = 64 * 1024;
constexpr int64_t VOCABULARY_ROWS = 250037;
using Vector = std::vector<float>;
struct ModelSpec {
	std::string name;
	size_t dimension;
	int64_t vocabulary_rows;
	std::string revision;
	bool uses_prefix = true;
	bool cls_pooling = false;
};
const ModelSpec &GetModelSpec(const std::string &name);
constexpr size_t CATALOGUE_CANDIDATES = 50;
size_t BucketLength(size_t length);
enum class Kind { Passage, Query };
Kind ParseKind(const std::string &kind);
std::string Prefix(const std::string &text, Kind kind);
std::string BoundedPrefix(const std::string &text, Kind kind, bool truncate, bool &truncated, bool uses_prefix = true);
//! Null rows are omitted; the model controls whether text receives a prefix.
std::optional<std::vector<int64_t>> Tokenize(const UnigramTokenizer &tokenizer, const std::optional<std::string> &text,
                                             Kind kind = Kind::Passage, bool truncate = true,
                                             int64_t vocabulary_rows = VOCABULARY_ROWS, bool *truncated = nullptr,
                                             bool uses_prefix = true);
struct Batch {
	size_t rows = 0, columns = 0;
	std::vector<size_t> source_rows;
	std::vector<int64_t> input_ids, attention_mask, token_type_ids;
};
//! Row-major [B,T], right padding and zero type IDs; each graph owns its position encoding.
Batch Layout(const std::vector<std::optional<std::vector<int64_t>>> &rows, int64_t pad_id);
//! Unpadded singleton layout, retained as the batching parity reference.
Batch Row(const Batch &batch, size_t row);
std::vector<Batch> Buckets(const std::vector<std::optional<std::vector<int64_t>>> &rows, int64_t pad_id);
std::vector<Vector> MeanPool(const std::vector<float> &hidden, const Batch &batch, size_t dimension = DIMENSION);
std::vector<Vector> ClsPool(const std::vector<float> &hidden, const Batch &batch, size_t dimension);
Vector Normalize(const Vector &pooled);
std::vector<std::optional<Vector>> Restore(const Batch &batch, const std::vector<Vector> &vectors, size_t input_rows);
// Owns immutable tokenizer/model resources; every forward leases the shared runtime pool.
class Embedder {
public:
	Embedder(const std::string &directory, const std::string &model, const std::string &format = "f32");
	std::vector<std::optional<Vector>> Embed(const std::vector<std::optional<std::string>> &texts,
	                                         Kind kind = Kind::Passage, bool bucketed = true, bool truncate = true,
	                                         bool coalesce = true, std::vector<bool> *truncation = nullptr);
	const ModelSpec &Spec() const {
		return spec_;
	}
	UnigramTokenizer &Tokenizer() {
		return tokenizer_;
	}
	TextGgmlModel &Runtime() {
		return *runtime_;
	}

private:
	const ModelSpec &spec_;
	UnigramTokenizer tokenizer_;
	std::unique_ptr<TextGgmlModel> runtime_;
};
// Shares only successfully initialized resources; failed/cancelled loads remain retryable.
std::shared_ptr<Embedder> AcquireEmbedder(const TextModelMetadata &metadata,
                                          const std::function<std::shared_ptr<Embedder>()> &loader);
void RegisterEmbedOptions(ExtensionLoader &loader);
void RegisterEmbedFunctions(ExtensionLoader &loader);
} // namespace text_embed
} // namespace anofox
} // namespace duckdb
