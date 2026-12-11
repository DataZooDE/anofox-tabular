#include "anofox_tokenizer_unigram.hpp"

namespace duckdb {
namespace anofox {

// Placeholder: the Unigram tokenizer is not implemented yet.
struct UnigramTokenizer::Impl {};

UnigramTokenizer::UnigramTokenizer() = default;
UnigramTokenizer::~UnigramTokenizer() = default;
bool UnigramTokenizer::Load(const std::string &) {
    return false;
}
bool UnigramTokenizer::IsLoaded() const {
    return false;
}
TokenizedInput UnigramTokenizer::Encode(const std::string &) const {
    return {};
}
TokenizedInput UnigramTokenizer::Encode(const std::string &, size_t) const {
    return {};
}
TokenizedInput UnigramTokenizer::EncodePair(const std::string &, const std::string &, size_t) const {
    return {};
}
int64_t UnigramTokenizer::SequenceEndTokenId() const {
    return -1;
}
int64_t UnigramTokenizer::PaddingTokenId() const {
    return -1;
}

} // namespace anofox
} // namespace duckdb
