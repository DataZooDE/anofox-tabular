#include "anofox_text_extract.hpp"
#include "anofox_trace.hpp"
#include "re2/re2.h"
#include "utf8proc.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <tuple>

namespace duckdb {
namespace anofox {
namespace text_extract {
namespace {
#include "anofox_text_extract_unicode.inc"
[[noreturn]] void Invalid(const std::string &message) {
	throw std::invalid_argument("text_extract: " + message);
}
std::vector<uint32_t> Runes(const std::string &text) {
	std::vector<uint32_t> out;
	for (size_t i = 0; i < text.size();) {
		utf8proc_int32_t cp;
		auto n = utf8proc_iterate(reinterpret_cast<const utf8proc_uint8_t *>(text.data() + i), text.size() - i, &cp);
		if (n <= 0)
			Invalid("input is not valid UTF-8");
		out.push_back(uint32_t(cp));
		i += size_t(n);
	}
	return out;
}
template <size_t N>
bool Contains(const std::pair<uint32_t, uint32_t> (&ranges)[N], uint32_t cp) {
	auto it = std::lower_bound(std::begin(ranges), std::end(ranges), cp,
	                           [](const auto &range, uint32_t value) { return range.second < value; });
	return it != std::end(ranges) && it->first <= cp;
}
std::string Lower(const std::string &word) {
	auto runes = Runes(word);
	std::string out;
	for (size_t i = 0; i < runes.size(); ++i) {
		uint32_t cp = runes[i];
		if (cp == 0x130) {
			out += "i\u0307";
			continue;
		}
		if (cp == 0x3a3) {
			size_t before = i, after = i + 1;
			while (before && Contains(IGNORABLE, runes[before - 1]))
				--before;
			while (after < runes.size() && Contains(IGNORABLE, runes[after]))
				++after;
			if (before && Contains(CASED, runes[before - 1]) &&
			    (after == runes.size() || !Contains(CASED, runes[after])))
				cp = 0x3c2;
		}
		auto it = std::lower_bound(std::begin(LOWER), std::end(LOWER), cp,
		                           [](const LowerEntry &e, uint32_t value) { return e.from < value; });
		if (it != std::end(LOWER) && it->from == cp)
			cp = it->to;
		utf8proc_uint8_t bytes[4];
		auto n = utf8proc_encode_char(cp, bytes);
		out.append(reinterpret_cast<const char *>(bytes), size_t(n));
	}
	return out;
}
std::vector<int64_t> Pieces(const UnigramTokenizer &tokenizer, const std::string &word) {
	auto encoded = tokenizer.Encode(word);
	// The pinned mDeBERTa TemplateProcessing is [CLS] A [SEP]. GLiNER2 calls
	// tokenizer.tokenize per schema slot / lowercased word, i.e. neither special.
	if (encoded.ids.size() < 2 || encoded.ids.front() != 1 || encoded.ids.back() != 2)
		Invalid("expected mDeBERTa [CLS]/[SEP] template");
	return {encoded.ids.begin() + 1, encoded.ids.end() - 1};
}
Window Prompt(const UnigramTokenizer &tokenizer, const std::vector<std::string> &labels) {
	Window w;
	w.labels = Labels(labels);
	auto append = [&](const std::string &s, bool marker = false) {
		if (marker)
			w.schema_indices.push_back(int64_t(w.input_ids.size()));
		auto ids = Pieces(tokenizer, s);
		if (ids.empty())
			Invalid("schema token has no subwords");
		w.input_ids.insert(w.input_ids.end(), ids.begin(), ids.end());
	};
	append("(");
	append("[P]", true);
	append("entities");
	append("(");
	for (const auto &label : w.labels) {
		append("[E]", true);
		append(label);
	}
	append(")");
	append(")");
	append("[SEP_TEXT]");
	if (w.input_ids.size() + 1 >= TOKEN_LIMIT)
		Invalid("label schema exceeds the 512-token budget (maximum 32 labels)");
	return w;
}
void Finish(Window &w, const UnigramTokenizer &tokenizer) {
	for (const auto &word : w.words) {
		w.word_indices.push_back(int64_t(w.input_ids.size()));
		auto ids = Pieces(tokenizer, word.text);
		if (ids.empty())
			Invalid("text word has no subwords");
		w.input_ids.insert(w.input_ids.end(), ids.begin(), ids.end());
	}
	if (w.input_ids.size() > TOKEN_LIMIT)
		Invalid("input exceeds 512 tokens; use overlapping windows");
	w.attention_mask.assign(w.input_ids.size(), 1);
	w.span_indices = SpanIndices(w.words.size());
}
bool Position(const Span &a, const Span &b) {
	return std::tie(a.start, a.end, a.label) < std::tie(b.start, b.end, b.label);
}
} // namespace
std::vector<std::string> Labels(const std::vector<std::string> &labels) {
	if (labels.empty())
		Invalid("labels must not be empty");
	std::vector<std::string> unique;
	for (const auto &s : labels) {
		if (s.empty())
			Invalid("label must not be empty");
		if (s.size() > 4096)
			Invalid("label exceeds 4096 bytes");
		Runes(s);
		if (std::find(unique.begin(), unique.end(), s) == unique.end())
			unique.push_back(s);
		if (unique.size() > MAX_LABELS)
			Invalid("label limit is 32");
	}
	return unique;
}
static std::vector<Word> Split(const std::string &original, bool normalize) {
	std::string text = original;
	if (normalize && (text.empty() || (text.back() != '.' && text.back() != '!' && text.back() != '?')))
		text += '.';
	if (text.size() > 16 * 1024 * 1024)
		Invalid("text exceeds 16 MiB");
	Runes(text); // Validate before passing to the Unicode regular expression.
	const std::string space = SPACE_CLASS;
	const auto nonspace = "[^" + space.substr(1);
	// Python re.IGNORECASE's four extra ASCII-range letters are explicit.
	const std::string letter = "a-zA-ZİıſK";
	static const duckdb_re2::RE2 pattern("(?:[hH][tT][tT][pP][sSſ]?://" + nonspace + "+|[wW][wW][wW]\\." + nonspace +
	                                     "+)" + "|[" + letter + "0-9._%+-]+@[" + letter + "0-9.-]+\\.[" + letter +
	                                     "]{2,}" + "|@[" + letter + "0-9_]+|" + WORD_CLASS + "+(?:[-_]" + WORD_CLASS +
	                                     "+)*|" + nonspace);
	if (!pattern.ok())
		Invalid("internal word pattern is invalid");
	std::vector<Word> result;
	duckdb_re2::StringPiece input(text), match;
	while (pattern.Match(input, 0, input.size(), duckdb_re2::RE2::UNANCHORED, &match, 1)) {
		size_t start = size_t(match.data() - text.data());
		result.push_back(
		    {Lower(std::string(match.data(), match.size())), start, std::min(start + match.size(), original.size())});
		input.remove_prefix(size_t(match.data() - input.data()) + match.size());
	}

	return result;
}
std::vector<Word> SplitWords(const std::string &text) {
	return Split(text, true);
}
std::vector<int64_t> SpanIndices(size_t words, size_t width) {
	if (!words || words > TOKEN_LIMIT || !width || width > MAX_WIDTH)
		Invalid("invalid span dimensions");
	std::vector<int64_t> result;
	result.reserve(words * width * 2);
	for (size_t start = 0; start < words; ++start)
		for (size_t w = 0; w < width; ++w) {
			result.push_back(int64_t(start));
			result.push_back(int64_t(std::min(start + w, words - 1)));
		}
	return result;
}
Window Prepare(const UnigramTokenizer &tokenizer, const std::string &text, const std::vector<std::string> &labels) {
	auto w = Prompt(tokenizer, labels);
	w.text = text;
	w.words = SplitWords(text);
	Finish(w, tokenizer);
	return w;
}
std::vector<Window> Windows(const UnigramTokenizer &tokenizer, const std::string &text,
                            const std::vector<std::string> &labels, size_t limit, size_t overlap) {
	auto prompt = Prompt(tokenizer, labels);
	if (limit > TOKEN_LIMIT || limit <= prompt.input_ids.size() + 1 || overlap >= limit)
		Invalid("invalid window budget or overlap");
	auto words = Split(text, false);
	if (words.empty())
		return {Prepare(tokenizer, text, labels)};
	const size_t terminal_cost = Pieces(tokenizer, ".").size();
	if (limit <= prompt.input_ids.size() + terminal_cost)
		Invalid("schema leaves no text budget");
	size_t budget = limit - prompt.input_ids.size() - terminal_cost;
	std::vector<size_t> costs;
	for (const auto &word : words)
		costs.push_back(Pieces(tokenizer, word.text).size());
	std::vector<Window> result;
	for (size_t start = 0; start < words.size();) {
		size_t end = start, size = 0;
		while (end < words.size() && costs[end] <= budget - size)
			size += costs[end++];
		if (end == start)
			Invalid("word exceeds token budget");
		size_t a = start ? words[start].start : 0, z = end == words.size() ? text.size() : words[end - 1].end;
		auto w = Prepare(tokenizer, text.substr(a, z - a), prompt.labels);
		w.byte_offset = a;
		if (w.input_ids.size() > limit)
			Invalid("window exceeds token budget");
		result.push_back(std::move(w));
		if (end == words.size())
			break;
		size_t next = end, retained = 0;
		while (next > start && (retained < overlap || end - next < MAX_WIDTH - 1))
			retained += costs[--next];
		if (next == start)
			Invalid("schema/word size leaves insufficient window progress");
		start = next;
	}
	if (result.size() > 1)
		AnofoxTrace(AnofoxLogLevel::Debug, "text_extract: split " + std::to_string(text.size()) + " bytes into " +
		                                       std::to_string(result.size()) + " overlapping windows");
	return result;
}
std::vector<Span> Merge(std::vector<Span> spans) {
	for (const auto &s : spans)
		if (s.start >= s.end || !std::isfinite(s.score) || s.score < 0 || s.score > 1)
			Invalid("invalid span bounds or confidence");
	std::sort(spans.begin(), spans.end(),
	          [](const Span &a, const Span &b) { return a.score != b.score ? a.score > b.score : Position(a, b); });
	std::vector<Span> selected;
	for (const auto &s : spans) {
		if (std::none_of(selected.begin(), selected.end(),
		                 [&](const Span &t) { return t.label == s.label && t.start < s.end && s.start < t.end; }))
			selected.push_back(s);
	}
	std::sort(selected.begin(), selected.end(), Position);
	return selected;
}
std::vector<Span> Decode(const Window &w, const std::vector<float> &logits, const std::vector<float> &counts,
                         float threshold) {
	if (!std::isfinite(threshold) || threshold < 0 || threshold > 1)
		Invalid("threshold must be in [0,1]");
	if (w.words.empty() || w.words.size() > TOKEN_LIMIT || w.labels.empty() || w.labels.size() > MAX_LABELS ||
	    logits.size() != w.labels.size() * w.words.size() * MAX_WIDTH || counts.empty())
		Invalid("logit dimensions do not match input");
	for (float v : counts)
		if (!std::isfinite(v))
			Invalid("nonfinite count logit");
	for (float v : logits)
		if (!std::isfinite(v))
			Invalid("nonfinite span logit");
	if (std::max_element(counts.begin(), counts.end()) == counts.begin())
		return {};
	std::vector<Span> spans;
	for (size_t l = 0; l < w.labels.size(); ++l)
		for (size_t s = 0; s < w.words.size(); ++s)
			for (size_t width = 0; width < MAX_WIDTH && s + width < w.words.size(); ++width) {
				float value = logits[(l * w.words.size() + s) * MAX_WIDTH + width];
				float score = value >= 0 ? 1.f / (1.f + std::exp(-value)) : std::exp(value) / (1.f + std::exp(value));
				size_t a = w.words[s].start, z = w.words[s + width].end;
				if (score >= threshold && a < z) {
					if (z > std::numeric_limits<size_t>::max() - w.byte_offset)
						Invalid("byte offset overflow");
					spans.push_back({w.labels[l], a + w.byte_offset, z + w.byte_offset, score});
				}
			}
	return Merge(std::move(spans));
}
std::vector<Span> Postprocess(const std::string &text, std::vector<Span> spans, bool extend_unit_periods) {
	if (!extend_unit_periods)
		return spans;
	Runes(text);
	// Reviewed EN/DE commerce vocabulary supplied by the owner, not learned from
	// fixtures: Stück, Packung/Paket, Karton, Flasche, Rolle, Beutel, Gebinde;
	// piece(s), package, carton, each, quantity. Duden D1/D2 distinguish written
	// abbreviations from SI symbols (which are deliberately excluded):
	// https://www.duden.de/sprachwissen/rechtschreibregeln/abkuerzungen
	// English PC/PCS/PKG commerce usage: CBP ACE CATAIR Appendix B.
	// These forms can take periods in prose; this is not a mandate to add periods
	// to trade codes. We only consume a period already present in the input.
	static constexpr const char *UNIT_ABBREVIATIONS[] = {
	    "stck", "stk", "st", "pck", "pkt", "ktn", "kart", "fl", "rl", "btl", "gb",
	    "pcs", "pc", "pkg", "ctn", "ea", "qty"};
	size_t extended = 0;
	for (auto &span : spans) {
		if (span.start >= span.end || span.end > text.size())
			Invalid("postprocessing span lies outside original text");
		if (span.label != "unit" || span.end == text.size() || text[span.end] != '.')
			continue;
		utf8proc_uint8_t *raw = nullptr;
		auto n = utf8proc_map(reinterpret_cast<const utf8proc_uint8_t *>(text.data() + span.start),
		                      span.end - span.start, &raw, UTF8PROC_CASEFOLD);
		std::unique_ptr<utf8proc_uint8_t, decltype(&std::free)> folded(raw, std::free);
		if (n < 0)
			Invalid("unit case-fold failed");
		std::string unit(reinterpret_cast<const char *>(folded.get()), size_t(n));
		if (std::none_of(std::begin(UNIT_ABBREVIATIONS), std::end(UNIT_ABBREVIATIONS),
		                 [&](const char *known) { return unit == known; }))
			continue;
		// Written abbreviations retain their existing period even at sentence end
		// (owner's Duden D2 policy). No continuation or sentence-boundary test.
		++span.end;
		++extended;
	}
	if (extended)
		AnofoxTrace(AnofoxLogLevel::Debug, "text_extract: extended " + std::to_string(extended) +
		                                       " unit abbreviation periods");
	// Preserve the per-label overlap contract if an extension touches another span.
	return Merge(std::move(spans));
}
} // namespace text_extract
} // namespace anofox
} // namespace duckdb
