#pragma once
#include "anofox_tokenizer_unigram.hpp"
#include <optional>

namespace duckdb {
namespace anofox {
namespace text_match {
constexpr size_t MAX_TOKENS = 512;
constexpr size_t EMBEDDING_ROWS = 250002;
// Half is the design contract. LongestFirst is only for HF tokenizer diagnostics.
enum class Truncation { Half, LongestFirst };
struct Pair {
	std::optional<std::string> a, b;
};
struct Batch {
	size_t rows = 0, sequence_length = 0;
	std::vector<size_t> row_indices;                             // NULL pairs are omitted; preserve original order.
	std::vector<int64_t> input_ids, attention_mask, segment_ids; // Row-major [B,T].
};
// Ordered XLM-R pair, four template specials, all segment IDs zero (type_vocab_size=1).
// Half caps each side at floor((max_tokens-4)/2); unused capacity is not transferred.
std::optional<TokenizedInput> Encode(const UnigramTokenizer &tokenizer, const std::optional<std::string> &a,
                                     const std::optional<std::string> &b, size_t max_tokens = MAX_TOKENS,
                                     bool truncate = true, Truncation policy = Truncation::Half);
Batch Prepare(const UnigramTokenizer &tokenizer, const std::vector<Pair> &pairs, size_t max_tokens = MAX_TOKENS,
              bool truncate = true, Truncation policy = Truncation::Half);
// Stable sigmoid in double; this is a relevance score, not an identity probability.
double Score(float logit);
std::vector<std::optional<double>> Scores(const Batch &batch, const std::vector<float> &logits,
                                          const std::vector<int64_t> &shape);
} // namespace text_match
} // namespace anofox
} // namespace duckdb
