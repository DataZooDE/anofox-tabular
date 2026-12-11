#include "anofox_text_extract.hpp"
#include <stdexcept>
namespace duckdb { namespace anofox { namespace text_extract {
std::vector<std::string> Labels(const std::vector<std::string> &) { throw std::logic_error("text_extract: not implemented"); }
std::vector<Word> SplitWords(const std::string &) { throw std::logic_error("text_extract: not implemented"); }
Window Prepare(const UnigramTokenizer &, const std::string &, const std::vector<std::string> &) { throw std::logic_error("text_extract: not implemented"); }
std::vector<Window> Windows(const UnigramTokenizer &, const std::string &, const std::vector<std::string> &, size_t, size_t) { throw std::logic_error("text_extract: not implemented"); }
std::vector<int64_t> SpanIndices(size_t, size_t) { throw std::logic_error("text_extract: not implemented"); }
std::vector<Span> Decode(const Window &, const std::vector<float> &, const std::vector<float> &, float) { throw std::logic_error("text_extract: not implemented"); }
std::vector<Span> Merge(std::vector<Span>) { throw std::logic_error("text_extract: not implemented"); }
} } }
