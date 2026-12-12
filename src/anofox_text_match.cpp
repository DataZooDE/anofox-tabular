#include "anofox_text_match.hpp"
#include "anofox_trace.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace duckdb {
namespace anofox {
namespace text_match {
namespace {
void Need(bool condition, const char *message) {
	if (!condition)
		throw std::invalid_argument(std::string("text_match_score: ") + message);
}
void Check(const TokenizedInput &x) {
	Need(x.ids.size() >= 4 && x.ids.size() == x.type_ids.size() && x.ids.size() == x.offsets.size(),
	     "invalid pair encoding shape");
	Need(x.ids.front() == 0 && x.ids.back() == 2, "expected XLM-R pair template");
	for (size_t i = 0; i < x.ids.size(); ++i) {
		Need(x.ids[i] >= 0 && x.ids[i] < int64_t(EMBEDDING_ROWS), "token outside embedding table");
		Need(x.type_ids[i] == 0, "BGE-large requires type_vocab_size=1 and zero segment IDs");
	}
}
} // namespace
std::optional<TokenizedInput> Encode(const UnigramTokenizer &tokenizer, const std::optional<std::string> &a,
                                     const std::optional<std::string> &b, size_t max_tokens, bool truncate,
                                     Truncation policy) {
	if (!a || !b)
		return std::nullopt;
	Need(max_tokens >= 4 && max_tokens <= MAX_TOKENS, "token window must be between 4 and 512");
	Need(policy == Truncation::Half || policy == Truncation::LongestFirst, "unknown truncation policy");
	Need(tokenizer.IsLoaded(), "tokenizer is not loaded");
	Need(tokenizer.MaxTokenId() < int64_t(EMBEDDING_ROWS) && tokenizer.PaddingTokenId() == 1,
	     "tokenizer does not match BGE-large embedding table");
	// Encode the whole pair first to enforce the tokenizer's combined input-byte budget.
	auto full = tokenizer.EncodePair(*a, *b);
	Check(full);
	if (policy == Truncation::LongestFirst) {
		Need(truncate || full.ids.size() <= max_tokens, "pair exceeds token window with truncate=false");
		return full.ids.size() <= max_tokens ? full : tokenizer.EncodePair(*a, *b, max_tokens);
	}
	auto left = tokenizer.EncodePair(*a, "");
	auto right = tokenizer.EncodePair("", *b);
	Check(left);
	Check(right);
	Need(left.ids[left.ids.size() - 3] == 2 && left.ids[left.ids.size() - 2] == 2 && right.ids[1] == 2 &&
	         right.ids[2] == 2,
	     "expected <s> A </s></s> B </s> template");
	const size_t budget = (max_tokens - 4) / 2;
	const bool cut = left.ids.size() - 4 > budget || right.ids.size() - 4 > budget;
	Need(truncate || !cut, "pair side exceeds half token budget with truncate=false");
	if (!cut)
		return full;
	AnofoxTrace(AnofoxLogLevel::Debug,
	            "text_match_score: truncating ordered pair to " + std::to_string(budget) + " content tokens per side");
	left = tokenizer.EncodePair(*a, "", budget + 4);
	right = tokenizer.EncodePair("", *b, budget + 4);
	// Drop the empty B terminator on the left and the empty A prefix on the right.
	left.ids.pop_back();
	left.type_ids.pop_back();
	left.offsets.pop_back();
	left.ids.insert(left.ids.end(), right.ids.begin() + 3, right.ids.end());
	left.type_ids.insert(left.type_ids.end(), right.type_ids.begin() + 3, right.type_ids.end());
	left.offsets.insert(left.offsets.end(), right.offsets.begin() + 3, right.offsets.end());
	Check(left);
	return left;
}
Batch Prepare(const UnigramTokenizer &tokenizer, const std::vector<Pair> &pairs, size_t max_tokens, bool truncate,
              Truncation policy) {
	Batch batch;
	batch.rows = pairs.size();
	std::vector<TokenizedInput> encoded;
	for (size_t i = 0; i < pairs.size(); ++i) {
		auto x = Encode(tokenizer, pairs[i].a, pairs[i].b, max_tokens, truncate, policy);
		if (!x)
			continue;
		batch.sequence_length = std::max(batch.sequence_length, x->ids.size());
		batch.row_indices.push_back(i);
		encoded.push_back(std::move(*x));
	}
	Need(encoded.empty() || batch.sequence_length <= SIZE_MAX / encoded.size(), "batch size overflow");
	size_t count = encoded.size() * batch.sequence_length;
	batch.input_ids.assign(count, 1);
	batch.attention_mask.assign(count, 0);
	batch.segment_ids.assign(count, 0);
	for (size_t i = 0; i < encoded.size(); ++i) {
		size_t start = i * batch.sequence_length;
		std::copy(encoded[i].ids.begin(), encoded[i].ids.end(), batch.input_ids.begin() + start);
		std::copy(encoded[i].type_ids.begin(), encoded[i].type_ids.end(), batch.segment_ids.begin() + start);
		std::fill_n(batch.attention_mask.begin() + start, encoded[i].ids.size(), 1);
	}
	return batch;
}
double Score(float logit) {
	Need(std::isfinite(logit), "nonfinite model logit");
	const double x = logit;
	return x >= 0 ? 1.0 / (1.0 + std::exp(-x)) : std::exp(x) / (1.0 + std::exp(x));
}
std::vector<std::optional<double>> Scores(const Batch &batch, const std::vector<float> &logits,
                                          const std::vector<int64_t> &shape) {
	Need(shape == std::vector<int64_t> {int64_t(batch.row_indices.size()), 1} &&
	         logits.size() == batch.row_indices.size(),
	     "expected one logit per non-NULL pair, shape [B,1]");
	std::vector<std::optional<double>> result(batch.rows);
	for (size_t i = 0; i < logits.size(); ++i) {
		auto row = batch.row_indices[i];
		Need(row < batch.rows && (i == 0 || row > batch.row_indices[i - 1]), "invalid batch row mapping");
		result[row] = Score(logits[i]);
	}
	return result;
}
} // namespace text_match
} // namespace anofox
} // namespace duckdb
