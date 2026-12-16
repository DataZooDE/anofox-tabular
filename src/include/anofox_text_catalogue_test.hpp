#pragma once
#include "duckdb/main/client_context_state.hpp"
#include <functional>
#include <atomic>
#include <string_view>
#include <vector>

namespace duckdb {
namespace anofox {
// C++-only injection seam. The deterministic implementation lives in test/cpp;
// neither SQL nor environment variables can install this connection state.
struct CatalogueTestEmbedder : ClientContextState {
	static constexpr const char *STATE = "anofox.catalogue.test_embedder";
	static constexpr const char *MODEL = "__anofox_catalogue_test_only";
	static constexpr size_t DIMENSION = 64;
	std::function<std::vector<float>(std::string_view)> embed;
	std::atomic<bool> published {false};
	void QueryBegin(ClientContext &) override {
		published = false;
	}
};
} // namespace anofox
} // namespace duckdb
