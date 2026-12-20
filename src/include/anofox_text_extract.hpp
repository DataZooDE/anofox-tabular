#pragma once

#include "anofox_text_runtime.hpp"
#include "anofox_tokenizer_unigram.hpp"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace duckdb {
class ClientContext;
class ExtensionLoader;
namespace anofox {
namespace text_extract {
constexpr size_t MAX_WIDTH = 8;
constexpr size_t MAX_LABELS = 32;
constexpr size_t TOKEN_LIMIT = 512;
// Floor for cached pre-threshold merged spans so garbage low-score candidates
// do not bloat the per-connection LRU while normal thresholds share one entry.
constexpr float CACHE_MIN_THRESHOLD = 0.01f;
constexpr const char *DEFAULT_MODEL = "gliner2-multi-v1";
constexpr const char *DEFAULT_FORMAT = "q8";
struct ExtractModelSpec {
	std::string name;
	std::string revision;
	std::string default_format;
};
const ExtractModelSpec &GetExtractModelSpec(const std::string &name);
std::string FormatFromRegistryTag(const std::string &tag);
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
// Owns immutable tokenizer, graph, and ggml executor for one GLiNER2 model/format.
class Extractor {
public:
	// format: "q8" (default, heldout2-gated) or "f32" (reference parity).
	Extractor(const std::string &directory, const std::string &model, const std::string &format = DEFAULT_FORMAT);
	// Runs windowing, inference, Merge, and Postprocess(..., true) at min_threshold
	// so callers can cache pre-threshold merged spans and filter per threshold.
	std::vector<Span> ExtractAll(const std::string &text, const std::vector<std::string> &labels,
	                             float min_threshold = CACHE_MIN_THRESHOLD);
	std::vector<Span> Extract(const std::string &text, const std::vector<std::string> &labels, float threshold = 0.5f);
	const ExtractModelSpec &Spec() const {
		return spec_;
	}
	const std::string &Format() const {
		return format_;
	}

private:
	const ExtractModelSpec &spec_;
	std::string format_;
	UnigramTokenizer tokenizer_;
	std::unique_ptr<TextGgmlModel> runtime_;
};
// Shares only successfully initialized resources; failed/cancelled loads remain retryable.
std::shared_ptr<Extractor> AcquireExtractor(const TextModelMetadata &metadata,
                                            const std::function<std::shared_ptr<Extractor>()> &loader);
void RegisterExtractOptions(ExtensionLoader &loader);
void RegisterExtractFunctions(ExtensionLoader &loader);
} // namespace text_extract
} // namespace anofox
} // namespace duckdb
