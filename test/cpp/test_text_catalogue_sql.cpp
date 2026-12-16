#include "catch.hpp"
#include "sqllogic_test_runner.hpp"
#include "anofox_text_catalogue.hpp"
#include "anofox_text_catalogue_test.hpp"
#include "anofox_text_embed.hpp"
#include "anofox_function_alias.hpp"
#include "duckdb/common/vector_operations/unary_executor.hpp"
#include <cstring>
#include <chrono>
#include <thread>

namespace {
// Exactly representable +/- 1/8 gives a unit 64-d vector without libm or
// platform-dependent std::hash. Deliberate repeated vectors exercise key ties.
std::vector<float> DeterministicEmbedding(std::string_view text) {
	uint64_t hash = 14695981039346656037ULL;
	for (unsigned char c : text) {
		hash ^= c;
		hash *= 1099511628211ULL;
	}
	std::vector<float> result(64);
	for (auto &value : result) {
		hash ^= hash >> 12;
		hash ^= hash << 25;
		hash ^= hash >> 27;
		value = hash & 1 ? 0.125F : -0.125F;
	}
	return result;
}
class CatalogueRunner : public duckdb::SQLLogicTestRunner {
public:
	CatalogueRunner() : SQLLogicTestRunner("") {
	}
	void LoadDatabase(duckdb::string path, bool extensions) override {
		SQLLogicTestRunner::LoadDatabase(path, extensions);
		duckdb::ExtensionLoader loader(*db->instance, "catalogue_sql_test");
		duckdb::anofox::text_embed::RegisterEmbedOptions(loader);
		duckdb::anofox::RegisterTextCatalogueFunctions(loader);
		auto hook = con->context->registered_state->GetOrCreate<duckdb::anofox::CatalogueTestEmbedder>(
		    duckdb::anofox::CatalogueTestEmbedder::STATE);
		hook->embed = DeterministicEmbedding;
		duckdb::ScalarFunction bits(
		    "catalogue_test_score_bits", {duckdb::LogicalTypeId::DOUBLE}, duckdb::LogicalTypeId::UBIGINT,
		    [](duckdb::DataChunk &input, duckdb::ExpressionState &, duckdb::Vector &output) {
			    duckdb::UnaryExecutor::Execute<double, uint64_t>(input.data[0], output, input.size(), [](double value) {
				    uint64_t bits;
				    std::memcpy(&bits, &value, sizeof(bits));
				    return bits;
			    });
		    });
		duckdb::anofox::RegisterScalarFunction(loader, std::move(bits));
		// NULL-only chunks cannot race ahead of catalogue publication. This
		// exercises an all-NULL local's spill buffering/finalization, not merely
		// the early return for a catalogue that has not been built yet.
		duckdb::ScalarFunction after_publish(
		    "catalogue_test_after_publish", {duckdb::LogicalTypeId::BIGINT}, duckdb::LogicalTypeId::VARCHAR,
		    [hook](duckdb::DataChunk &, duckdb::ExpressionState &, duckdb::Vector &output) {
			    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
			    while (!hook->published.load()) {
				    if (std::chrono::steady_clock::now() >= deadline)
					    throw duckdb::InvalidInputException("test catalogue was not published before NULL input");
				    std::this_thread::sleep_for(std::chrono::milliseconds(1));
			    }
			    output.SetVectorType(duckdb::VectorType::CONSTANT_VECTOR);
			    duckdb::ConstantVector::SetNull(output, true);
		    });
		duckdb_compat::SetStability(after_publish, duckdb::FunctionStability::VOLATILE);
		duckdb::anofox::RegisterScalarFunction(loader, std::move(after_publish));
	}
};
} // namespace
TEST_CASE("test/sql/text_catalogue_deterministic", "[catalogue-sql]") {
	CatalogueRunner runner;
	runner.ExecuteFile(ANOFOX_CATALOGUE_SQL_TEST);
}
