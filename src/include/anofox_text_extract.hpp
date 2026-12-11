#pragma once

#include "anofox_tokenizer_unigram.hpp"
#include <string>
#include <vector>

namespace duckdb {
namespace anofox {
namespace text_extract {
constexpr size_t MAX_WIDTH = 8;
constexpr size_t MAX_LABELS = 32;
constexpr size_t TOKEN_LIMIT = 512;
struct Word {
	std::string text;  // Python Unicode lowercase, before Unigram normalization.
	size_t start, end; // original UTF-8 bytes; synthetic final '.' has start == end.
};
struct Span {
	std::string label;
	size_t start, end;
	float score;
};
struct Window {
	size_t byte_offset = 0;
	std::string text;
	std::vector<std::string> labels;
	std::vector<Word> words;
	std::vector<int64_t> input_ids, attention_mask, word_indices, schema_indices, span_indices;
};
std::vector<std::string> Labels(const std::vector<std::string> &labels);
std::vector<Word> SplitWords(const std::string &text);
Window Prepare(const UnigramTokenizer &tokenizer, const std::string &text, const std::vector<std::string> &labels);
std::vector<Window> Windows(const UnigramTokenizer &tokenizer, const std::string &text,
                            const std::vector<std::string> &labels, size_t limit = TOKEN_LIMIT, size_t overlap = 64);
std::vector<int64_t> SpanIndices(size_t words, size_t width = MAX_WIDTH);
std::vector<Span> Decode(const Window &window, const std::vector<float> &logits, const std::vector<float> &counts,
                         float threshold = 0.5f);
// Stable confidence-first selection per label, also used to merge overlapping windows.
std::vector<Span> Merge(std::vector<Span> spans);
// Apply once after window merging, using byte offsets in the complete original text.
// False preserves raw model bounds; true attaches a following written-abbreviation period.
std::vector<Span> Postprocess(const std::string &text, std::vector<Span> spans, bool extend_unit_periods = true);
} // namespace text_extract
} // namespace anofox
} // namespace duckdb
