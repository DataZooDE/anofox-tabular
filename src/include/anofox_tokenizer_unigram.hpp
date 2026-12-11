#pragma once

#include "anofox_ner.hpp"

namespace duckdb {
namespace anofox {

//! Immutable HF Unigram tokenizer. Offsets refer to the original UTF-8 bytes;
//! pair offsets are relative to their own input. Template specials have (0, 0).
class UnigramTokenizer final : public ITokenizer {
public:
    UnigramTokenizer();
    ~UnigramTokenizer() override;
    bool Load(const std::string &path) override;
    bool IsLoaded() const override;
    TokenizedInput Encode(const std::string &text) const override;
    //! max_length includes template tokens; 0 disables truncation.
    TokenizedInput Encode(const std::string &text, size_t max_length) const override;
    TokenizedInput EncodePair(const std::string &a, const std::string &b, size_t max_length = 0) const override;
    int64_t SequenceEndTokenId() const override;
    int64_t PaddingTokenId() const override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace anofox
} // namespace duckdb
