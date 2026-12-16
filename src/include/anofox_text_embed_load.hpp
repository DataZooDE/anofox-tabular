#pragma once
#include "anofox_text_embed.hpp"

namespace duckdb {
namespace anofox {
namespace text_embed {
//! Shared SQL-context provisioning and process cache used by embedding consumers.
//! Caller establishes TextInterruptScope. Does not select a model: selection is bound.
std::shared_ptr<Embedder> LoadEmbedder(ClientContext &context, const std::string &model);
} // namespace text_embed
} // namespace anofox
} // namespace duckdb
