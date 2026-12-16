#include "catch.hpp"
#include "anofox_text_numbers.hpp"
#include "anofox_text_catalogue_score.hpp"
#include "anofox_text_catalogue_parallel.hpp"
#include <thread>
#include <chrono>
#include <limits>
#include "duckdb/common/re2_regex.hpp"
#include <fstream>
#include <iomanip>
#include <sstream>
#ifndef ANOFOX_TEXT_NUMBERS_GOLDEN
#define ANOFOX_TEXT_NUMBERS_GOLDEN "test/data/text_numbers/development.golden"
#endif
using namespace duckdb::anofox::text_numbers;

TEST_CASE("test/cpp/text_catalogue_parallel_map", "[catalogue-partitions]") {
	duckdb::anofox::catalogue::WorkPool pool(4);
	std::atomic<int> active {0}, peak {0};
	auto result = duckdb::anofox::catalogue::ParallelMap(
	    16, 4,
	    [&](size_t i) {
		    int now = ++active, previous = peak;
		    while (previous < now && !peak.compare_exchange_weak(previous, now)) {
		    }
		    std::this_thread::sleep_for(std::chrono::milliseconds(2));
		    --active;
		    return i;
	    },
	    &pool);
	CHECK(peak > 1);
	CHECK(peak <= 4);
	for (size_t i = 0; i < result.size(); ++i)
		CHECK(result[i] == i);
	CHECK_THROWS(duckdb::anofox::catalogue::ParallelMap(
	    16, 4,
	    [](size_t i) -> size_t {
		    if (i == 3)
			    throw std::runtime_error("inference failed");
		    return i;
	    },
	    &pool));
	CHECK(duckdb::anofox::catalogue::ParallelMap(0, 4, [](size_t i) { return i; }, &pool).empty());
}

TEST_CASE("test/cpp/text_numbers_rules", "[text-numbers]") {
	CHECK(Tokens("DN-025.00 PN 16,0") == TokenSet {"dn:25", "pressure:16"});
	CHECK(Tokens("2,50 kW 2500 W 0.4 kV 400V") == TokenSet {"power:2500", "voltage:400"});
	CHECK(Tokens("0,00010 m 0.01cm 0,1mm") == TokenSet {"length:0.1"});
	CHECK(Tokens("1.6 MPa 1600kPa 16bar PN16") == TokenSet {"pressure:16"});
	CHECK(Tokens("2 × 3,50 x 4 cm") == TokenSet {"tuple:length:20,35,40"});
	CHECK(Tokens("1x2x3x4 mm 4 x 3 x 2 x 1mm") == TokenSet {"tuple:length:1,2,3,4", "tuple:length:4,3,2,1"});
	CHECK(Tokens("DIN-001:2 ISO 4017 EN 10216-2") ==
	      TokenSet {"standard:din:001:2", "standard:iso:4017", "standard:en:10216-2"});
	CHECK(Tokens("6205-2RS 6205-ZZ 2026-12-10") == TokenSet {"code:6205-2rs", "code:6205-zz"});
	CHECK(Tokens("4-pole 4 poles 04polig B03 S1 abc2,500") ==
	      TokenSet {"poles:4", "code:b:3", "code:s:1", "code:abc:2.5"});
	CHECK(Tokens("DN32 PN16 ISO4017 10x20mm NPS 1/2 inch") ==
	      TokenSet {"dn:32", "pressure:16", "standard:iso:4017", "tuple:length:10,20", "dn:15"});
	CHECK(Tokens("quantity 73 position 4 2026-12-10 1/2 inch 24\" ABCD3") == TokenSet {});
	// Unsupported notation is not generalized: retain numeric.py's partial matches.
	CHECK(Tokens("1e3 W 1-2mm 1,000W") == TokenSet {"length:2", "power:1"});
	CHECK(Tokens("NPS 7 NPS 1  1/4") == TokenSet {}); // fixed literal table, including mixed-fraction spacing
	CHECK(Tokens("1mm x 2cm") == TokenSet {"length:1", "length:20"});
	CHECK(Jaccard({}, {}) == 0);
	CHECK(Jaccard({"dn:25"}, {}) == 0);
	CHECK(Jaccard({"dn:25", "pressure:16"}, {"dn:25", "power:100"}) == Approx(1.0 / 3));
	CHECK(Jaccard(Tokens("DN25 DN25"), Tokens("NPS 1")) == 1);
}
TEST_CASE("test/cpp/text_numbers_nps", "[text-numbers]") {
	const std::pair<const char *, int> table[] = {
	    {"1/8", 6},  {"1/4", 8},    {"3/8", 10}, {"1/2", 15},   {"3/4", 20}, {"1", 25},   {"1 1/4", 32}, {"1 1/2", 40},
	    {"2", 50},   {"2 1/2", 65}, {"3", 80},   {"3 1/2", 90}, {"4", 100},  {"5", 125},  {"6", 150},    {"8", 200},
	    {"10", 250}, {"12", 300},   {"14", 350}, {"16", 400},   {"18", 450}, {"20", 500}, {"22", 550},   {"24", 600}};
	for (const auto &entry : table) {
		INFO(entry.first);
		CHECK(Tokens(std::string("NPS ") + entry.first + " inch") == TokenSet {"dn:" + std::to_string(entry.second)});
		CHECK(Tokens(std::string("nps") + entry.first + "″") == TokenSet {"dn:" + std::to_string(entry.second)});
	}
}
TEST_CASE("test/cpp/text_numbers_python_parity", "[text-numbers]") {
	std::ifstream in(ANOFOX_TEXT_NUMBERS_GOLDEN);
	REQUIRE(in.good());
	size_t records = 0;
	std::string id, text, expected;
	while (in >> std::quoted(id) >> std::quoted(text) >> std::quoted(expected)) {
		INFO(id);
		INFO(text);
		TokenSet gold;
		std::istringstream tokens(expected);
		std::string token;
		while (std::getline(tokens, token, '|'))
			gold.insert(token);
		CHECK(Tokens(text) == gold);
		++records;
	}
	REQUIRE(in.eof());
	CHECK(records == 5400);
}

TEST_CASE("test/cpp/text_numbers_long_input", "[text-numbers]") {
	// Long free text must not exhaust the regex engine's stack.
	CHECK(Tokens(std::string(65536, '9') + " unlabelled") == TokenSet {});
	CHECK(Tokens(std::string(65536, 'a') + " DN25") == TokenSet {});
	CHECK(Tokens("DN٢٥ ٢٥mm") == TokenSet {});
	CHECK(Tokens("M10ä äDN25 4 polig PN 16 25 mm NPS 1 1/4") == TokenSet {"poles:4", "pressure:16", "length:25"});
}

TEST_CASE("test/cpp/text_numbers_tversky", "[text-numbers]") {
	const auto q = Tokens("DN32");
	CHECK(Tversky(q, Tokens("DN32 PN16 S1")) == Approx(2.0 / 3));
	CHECK(Tversky(q, Tokens("DN32 PN16")) == Approx(0.8));
	CHECK(Tversky(q, Tokens("DN40 PN16")) == 0);
	CHECK(Tversky({}, Tokens("DN32")) == 0);
	CHECK(Tversky(q, {}) == 0);
	CHECK(Tversky(Tokens("DN32 DN32"), q) == 1);
	CHECK(0.8 + 0.75 * Tversky(q, Tokens("DN32 PN16 S1")) == Approx(1.3));
	// Identical cosine supplied to both candidates isolates a genuine ranking flip.
	const auto request = Tokens("DN32 PN16");
	const auto correct = Tokens("DN32 PN16 S1 400V 2kW");
	const auto wrong = Tokens("DN32");
	CHECK(Jaccard(request, correct) < Jaccard(request, wrong));
	CHECK(Tversky(request, correct) == Approx(8.0 / 11));
	CHECK(Tversky(request, wrong) == Approx(0.5));
	CHECK(0.8 + 0.75 * Tversky(request, correct) > 0.8 + 0.75 * Tversky(request, wrong));
	// Missing query fields cost 1; catalogue-only fields cost .25 (asymmetric).
	CHECK(Tversky(Tokens("DN32 PN16"), Tokens("DN32 S1")) == Approx(1.0 / 2.25));
}

// The runner links both extension internals and DuckDB's shared library. Keep
// their RE2 ownership separate: DuckDB's Regex constructor lives in the library.
TEST_CASE("test/cpp/text_numbers_regex_lifetime", "[text-numbers][regex-lifetime]") {
	CHECK(Tokens("DN32") == TokenSet {"dn:32"});
	duckdb_re2::Regex regex("DN[0-9]+");
	CHECK(duckdb_re2::RegexMatch("DN32", regex));
}

TEST_CASE("test/cpp/text_numbers_byte_cap", "[text-numbers][catalogue-review]") {
	CHECK(Tokens("DN32 " + std::string(65531, ' ') + " PN16") == TokenSet {"dn:32"});
	CHECK(Tokens(std::string(65532, ' ') + "DN32") == TokenSet {"dn:32"});
	CHECK(Tokens(std::string(65535, ' ') + "× DN50") == TokenSet {});
}

TEST_CASE("test/cpp/text_catalogue_dot_score", "[catalogue-review]") {
	using duckdb::anofox::CatalogueDotScore;
	CHECK(CatalogueDotScore({0, 0}, {1, 0}) == 0);
	CHECK(CatalogueDotScore({std::numeric_limits<float>::quiet_NaN(), 0}, {1, 0}) == 0);
	CHECK(CatalogueDotScore({std::numeric_limits<float>::infinity(), 0}, {1, 0}) == 0);
	CHECK(CatalogueDotScore({0.6f, 0.8f}, {1, 0}) == Approx(0.6));
	CHECK(CatalogueDotScore({1.000001f}, {1}) == 1);
	CHECK(CatalogueDotScore({-1.000001f}, {1}) == -1);
	CHECK(CatalogueDotScore({1, 0}, {-1, 0}) == -1);
}

#include "anofox_text_catalogue_partition.hpp"
#include <future>
#include <random>
#include <cstring>
TEST_CASE("test/cpp/text_catalogue_partition_merge", "[catalogue-partitions]") {
	using namespace duckdb::anofox::catalogue;
	std::mt19937 random(847);
	for (size_t trial = 0; trial < 80; ++trial) {
		std::vector<Hit> rows;
		for (size_t i = 0; i < 257; ++i)
			rows.push_back({double(random() % 9) / 8, int32_t(random() % 23), i, i});
		auto sorted = rows;
		std::sort(sorted.begin(), sorted.end(), Better);
		TopTwo expected;
		expected.hits[0] = sorted[0];
		for (const auto &hit : sorted)
			if (hit.key != sorted[0].key) {
				expected.hits[1] = hit;
				break;
			}
		for (size_t partitions : {size_t(1), size_t(7), size_t(32)}) {
			for (bool parallel : {false, true}) {
				std::vector<TopTwo> partials(partitions);
				auto work = [&](size_t p) {
					TopTwo result;
					for (size_t i = p; i < rows.size(); i += partitions)
						result.Add(rows[i]);
					return result;
				};
				// Bound concurrency to eight workers.
				for (size_t begin = 0; begin < partitions; begin += 8) {
					std::vector<std::future<TopTwo>> futures;
					for (size_t p = begin; p < std::min(partitions, begin + 8); ++p)
						futures.push_back(std::async(parallel ? std::launch::async : std::launch::deferred, work, p));
					for (size_t p = begin; p < std::min(partitions, begin + 8); ++p)
						partials[p] = futures[p - begin].get();
				}
				std::shuffle(partials.begin(), partials.end(), random);
				TopTwo merged;
				for (auto &part : partials)
					merged.Merge(part);
				for (size_t i = 0; i < 2; ++i) {
					CHECK(merged.hits[i].key == expected.hits[i].key);
					CHECK(merged.hits[i].row == expected.hits[i].row);
					CHECK(std::memcmp(&merged.hits[i].score, &expected.hits[i].score, sizeof(double)) == 0);
				}
			}
		}
	}
}

#include "anofox_text_catalogue_blocks.hpp"
TEST_CASE("test/cpp/text_catalogue_block_kernel", "[catalogue-partitions]") {
	using namespace duckdb::anofox;
	std::mt19937 random(993);
	const size_t dimension = 768, rows = 97;
	std::vector<std::vector<float>> vectors(rows, std::vector<float>(dimension));
	std::vector<TokenSet> sets;
	for (size_t r = 0; r < rows; ++r) {
		double norm = 0;
		for (auto &v : vectors[r]) {
			v = float(int(random() % 101) - 50);
			norm += double(v) * v;
		}
		for (auto &v : vectors[r])
			v /= float(std::sqrt(norm));
		sets.push_back(Tokens("DN" + std::to_string(r % 11) + " PN16"));
	}
	for (auto query_tokens : {TokenSet {}, Tokens("DN3 PN16"), Tokens("DN99")}) {
		catalogue::TopTwo oracle;
		for (size_t r = 0; r < rows; ++r)
			oracle.Add({CatalogueDotScore(vectors[3], vectors[r]) + .75 * Tversky(query_tokens, sets[r]),
			            int32_t(r % 19), r, r});
		for (size_t partitions : {size_t(1), size_t(3), size_t(8)}) {
			std::vector<std::shared_ptr<const catalogue::Block>> blocks;
			for (size_t p = 0; p < partitions; ++p) {
				auto block = std::make_shared<catalogue::Block>(dimension, (rows + partitions - 1) / partitions);
				CHECK(reinterpret_cast<uintptr_t>(block->vectors.get()) % 64 == 0);
				std::vector<TokenSet> tokens;
				for (size_t r = p; r < rows; r += partitions) {
					std::copy(vectors[r].begin(), vectors[r].end(), block->vectors.get() + block->count * dimension);
					++block->count;
					block->keys.push_back(int32_t(r % 19));
					block->rows.push_back(r);
					block->orders.push_back(r);
					tokens.push_back(sets[r]);
				}
				block->Finish(tokens);
				blocks.push_back(block);
			}
			std::shuffle(blocks.begin(), blocks.end(), random);
			std::vector<std::future<catalogue::TopTwo>> workers;
			for (auto block : blocks)
				workers.push_back(std::async(std::launch::async, [&, block] {
					catalogue::TopTwo top;
					block->Score(vectors[3].data(), query_tokens, top);
					return top;
				}));
			catalogue::TopTwo actual;
			for (auto &worker : workers)
				actual.Merge(worker.get());
			for (size_t i = 0; i < 2; ++i) {
				CHECK(actual.hits[i].key == oracle.hits[i].key);
				CHECK(actual.hits[i].row == oracle.hits[i].row);
				CHECK(std::memcmp(&actual.hits[i].score, &oracle.hits[i].score, sizeof(double)) == 0);
			}
		}
	}
}

TEST_CASE("test/cpp/text_catalogue_block_nonfinite", "[catalogue-partitions]") {
	using namespace duckdb::anofox::catalogue;
	Block block(2, 2);
	block.count = 2;
	block.keys = {0, 1};
	block.rows = {0, 1};
	block.orders = {0, 1};
	block.vectors[0] = block.vectors[1] = 0;
	block.vectors[2] = std::numeric_limits<float>::quiet_NaN();
	block.vectors[3] = 1;
	block.Finish({{}, {}});
	const float query[] = {1, 0};
	TopTwo result;
	block.Score(query, {}, result);
	CHECK(result.hits[0].key == 0);
	CHECK(result.hits[0].score == 0);
	CHECK(result.hits[1].score == 0);
}

#include "anofox_text_catalogue.hpp"
#include "anofox_text_embed.hpp"
#include "anofox_function_alias.hpp"
#include "duckdb.hpp"
#include <thread>
#include <mutex>
#include <set>

TEST_CASE("test/cpp/text_catalogue_parallel_operator", "[catalogue-partitions]") {
	duckdb::DuckDB db(nullptr);
	duckdb::ExtensionLoader loader(*db.instance, "catalogue_parallel_test");
	duckdb::anofox::text_embed::RegisterEmbedOptions(loader);
	duckdb::anofox::RegisterTextCatalogueFunctions(loader);
	std::mutex mutex;
	std::set<std::thread::id> workers;
	duckdb::ScalarFunction marker(duckdb_compat::FunctionName("catalogue_thread_marker"),
	                              {duckdb::LogicalTypeId::BIGINT}, duckdb::LogicalTypeId::BIGINT,
	                              [&](duckdb::DataChunk &input, duckdb::ExpressionState &, duckdb::Vector &output) {
		                              {
			                              std::lock_guard<std::mutex> guard(mutex);
			                              workers.insert(std::this_thread::get_id());
		                              }
		                              // Give source tasks time to overlap; no model or external resource is needed.
		                              std::this_thread::sleep_for(std::chrono::milliseconds(1));
		                              output.Reference(input.data[0]);
	                              });
	loader.RegisterFunction(marker);
	duckdb::Connection connection(db);
	REQUIRE_FALSE(connection.Query("SET threads=8")->HasError());
	REQUIRE_FALSE(connection.Query("CREATE TABLE parallel_base AS SELECT i FROM range(1000000) r(i)")->HasError());
	REQUIRE_FALSE(connection.Query("CREATE TABLE empty_catalogue(id INTEGER, txt VARCHAR)")->HasError());
	REQUIRE_FALSE(connection
	                  .Query("CREATE VIEW parallel_requests AS SELECT catalogue_thread_marker(i) AS marker, 'DN32' AS "
	                         "txt FROM parallel_base")
	                  ->HasError());
	for (int threads : {1, 8}) {
		workers.clear();
		REQUIRE_FALSE(connection.Query("SET threads=" + std::to_string(threads))->HasError());
		auto result = connection.Query("SELECT sum(marker),count(*) FROM "
		                               "text_map_to_catalogue('parallel_requests','txt','empty_catalogue','id','txt')");
		INFO((result->HasError() ? result->GetError() : "query succeeded"));
		REQUIRE_FALSE(result->HasError());
		auto chunk = result->Fetch();
		REQUIRE(chunk);
		CHECK(chunk->GetValue(1, 0).GetValue<int64_t>() == 1000000);
		if (threads == 1)
			CHECK(workers.size() == 1);
		else
			CHECK(workers.size() > 1);
		CHECK(workers.size() <= size_t(threads));
	}
}

TEST_CASE("test/cpp/text_catalogue_parallel_cancel", "[catalogue-partitions]") {
	duckdb::anofox::catalogue::WorkPool pool(8);
	std::atomic<size_t> started {0};
	CHECK_THROWS(duckdb::anofox::catalogue::ParallelMap(
	    10000, 8,
	    [&](size_t i) {
		    ++started;
		    if (i == 0)
			    throw std::runtime_error("stop remaining work");
		    std::this_thread::sleep_for(std::chrono::microseconds(20));
		    return i;
	    },
	    &pool));
	CHECK(started.load() < 10000);
	// All started work is joined and the pool remains reusable.
	CHECK(duckdb::anofox::catalogue::ParallelMap(1, 8, [](size_t) { return 7; }, &pool)[0] == 7);
}

TEST_CASE("test/cpp/text_catalogue_score_range", "[catalogue-partitions]") {
	using namespace duckdb::anofox::catalogue;
	Block block(2, 4);
	block.count = 4;
	block.keys = {0, 1, 2, 3};
	block.rows = {0, 1, 2, 3};
	block.orders = {0, 1, 2, 3};
	for (size_t r = 0; r < 4; ++r) {
		block.vectors[2 * r] = 1;
		block.vectors[2 * r + 1] = 0;
	}
	block.Finish({{"dn:32"}, {"dn:32"}, {"dn:32"}, {"pressure:16"}});
	const float query[] = {1, 0};
	std::vector<uint32_t> scratch;
	TopTwo part;
	block.ScoreRange(query, {"dn:32"}, part, scratch, 2, 4);
	CHECK(part.hits[0].key == 2);
	CHECK(part.hits[1].key == 3);
	TopTwo empty;
	block.ScoreRange(query, {"dn:32"}, empty, scratch, 2, 2);
	CHECK(empty.hits[0].key == -1);
	TopTwo whole, tiled;
	block.Score(query, {"dn:32"}, whole, scratch);
	for (size_t begin = 0; begin < 4; ++begin)
		block.ScoreRange(query, {"dn:32"}, tiled, scratch, begin, begin + 1);
	for (size_t i = 0; i < 2; ++i) {
		CHECK(whole.hits[i].key == tiled.hits[i].key);
		CHECK(std::memcmp(&whole.hits[i].score, &tiled.hits[i].score, sizeof(double)) == 0);
	}
}

TEST_CASE("test/cpp/text_catalogue_prepared_overlap", "[catalogue-partitions]") {
	using namespace duckdb::anofox::catalogue;
	Block block(2, 3);
	for (size_t r = 0; r < 3; r++) {
		block.vectors[r * 2] = 1;
		block.vectors[r * 2 + 1] = 0;
		block.keys.push_back(int32_t(r));
		block.rows.push_back(r);
		block.orders.push_back(r);
	}
	block.count = 3;
	block.Finish({{"dn:32", "pressure:16"}, {"dn:40"}, {"dn:32"}});
	std::vector<uint32_t> overlap;
	block.PrepareOverlap({"dn:32"}, overlap);
	CHECK(overlap == std::vector<uint32_t> {1, 0, 1});
	float query[] = {1, 0};
	TopTwo expected, actual;
	block.Score(query, {"dn:32"}, expected);
	for (size_t r = 0; r < 3; r++)
		block.ScorePreparedRange(query, 1, overlap, actual, r, r + 1);
	for (size_t r = 0; r < 2; r++) {
		CHECK(actual.hits[r].key == expected.hits[r].key);
		CHECK(std::memcmp(&actual.hits[r].score, &expected.hits[r].score, sizeof(double)) == 0);
	}
	block.PrepareOverlap({}, overlap);
	CHECK(overlap.empty());
}

TEST_CASE("test/cpp/text_catalogue_dot_scalar_oracle", "[catalogue-partitions]") {
	std::mt19937 random(754);
	for (size_t count : {0, 1, 7, 8, 9, 15, 16, 17, 384, 768})
		for (size_t offset = 0; offset < 8; ++offset) {
			std::vector<float> a(count + offset), b(count + offset);
			for (auto &v : a)
				v = float(int(random() % 101) - 50) / 1000;
			for (auto &v : b)
				v = float(int(random() % 101) - 50) / 1000;
			double lanes[8] = {};
			for (size_t i = 0; i < count; ++i) {
				const float product = a[i + offset] * b[i + offset];
				lanes[i % 8] += double(product);
			}
			double expected = 0;
			for (auto lane : lanes)
				expected += lane;
			const auto actual = duckdb::anofox::CatalogueDotScore(a.data() + offset, b.data() + offset, count);
			CHECK(std::memcmp(&actual, &expected, sizeof(double)) == 0);
		}
}

TEST_CASE("test/cpp/text_catalogue_registration_idempotent", "[catalogue-partitions]") {
	duckdb::DuckDB db(nullptr);
	duckdb::ExtensionLoader loader(*db.instance, "catalogue_registration_test");
	duckdb::anofox::text_embed::RegisterEmbedOptions(loader);
	REQUIRE_NOTHROW(duckdb::anofox::RegisterTextCatalogueFunctions(loader));
	REQUIRE_NOTHROW(duckdb::anofox::RegisterTextCatalogueFunctions(loader));
	duckdb::Connection connection(db);
	REQUIRE_FALSE(
	    connection.Query("CREATE TABLE requests(txt VARCHAR); INSERT INTO requests VALUES ('DN32')")->HasError());
	REQUIRE_FALSE(connection.Query("CREATE TABLE catalogue(id INTEGER, txt VARCHAR)")->HasError());
	for (const auto *name : {"text_map_to_catalogue", "anofox_tab_text_map_to_catalogue"}) {
		auto result = connection.Query(std::string("SELECT match_id IS NULL FROM ") + name +
		                               "('requests','txt','catalogue','id','txt')");
		INFO((result->HasError() ? result->GetError() : "query succeeded"));
		REQUIRE_FALSE(result->HasError());
		CHECK(result->Fetch()->GetValue(0, 0).GetValue<bool>());
	}
	REQUIRE_FALSE(connection.Query("SELECT * FROM __anofox_text_catalogue_metrics()")->HasError());
}

TEST_CASE("test/cpp/text_catalogue_pool_drains_on_stop", "[catalogue-partitions]") {
	using duckdb::anofox::catalogue::WorkPool;
	std::vector<std::future<void>> futures;
	std::atomic<size_t> completed {0};
	{
		WorkPool pool(2);
		for (size_t i = 0; i < 100; ++i)
			futures.push_back(pool.Submit([&] { ++completed; }));
	}
	for (auto &future : futures)
		REQUIRE_NOTHROW(future.get());
	CHECK(completed == 100);
}

#include "anofox_text_catalogue_workspace.hpp"
TEST_CASE("test/cpp/text_catalogue_workspace_holders", "[catalogue-partitions]") {
	duckdb::anofox::catalogue::WorkspaceUsage usage;
	std::mutex mutex;
	std::atomic<size_t> ready {0};
	// Dedicated threads: std::async may share a bounded pool (MSVC), which would
	// leave the eight-way rendezvous below waiting forever on small runners.
	std::vector<std::thread> workers;
	for (size_t i = 0; i < 8; ++i)
		workers.emplace_back([&] {
			++ready;
			while (ready != 8)
				std::this_thread::yield();
			duckdb::anofox::catalogue::WorkspaceGuard guard(mutex, usage);
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
		});
	for (auto &worker : workers)
		worker.join();
	CHECK(usage.peak_holders.load() == 1);
	CHECK(usage.active_holders.load() == 0);
	try {
		duckdb::anofox::catalogue::WorkspaceGuard guard(mutex, usage);
		throw std::runtime_error("release on exception");
	} catch (const std::runtime_error &) {
	}
	CHECK(usage.active_holders.load() == 0);
}

TEST_CASE("test/cpp/text_catalogue_missing_handle", "[catalogue-partitions]") {
	duckdb::DuckDB db(nullptr);
	duckdb::ExtensionLoader loader(*db.instance, "catalogue_handle_test");
	duckdb::anofox::text_embed::RegisterEmbedOptions(loader);
	duckdb::anofox::RegisterTextCatalogueFunctions(loader);
	duckdb::Connection connection(db);
	auto result = connection.Query("SELECT * FROM __anofox_text_catalogue_scan("
	                               "(SELECT 'DN32' txt, 987654::UBIGINT handle, NULL::INTEGER key_template),"
	                               "0::UBIGINT,true,NULL::DOUBLE,'granite-embedding-278m-multilingual')");
	REQUIRE(result->HasError());
	INFO(result->GetError());
	CHECK(result->GetError().find("missing catalogue handle 987654") != std::string::npos);
}
