#include "catch.hpp"
#include "anofox_text_match.hpp"
#include <cmath>
#include <limits>
using namespace duckdb::anofox::text_match;
TEST_CASE("test/cpp/text_match_scores", "[text-match]") {
	CHECK(Score(0) == 0.5);
	CHECK(Score(1000) == 1.0);
	CHECK(Score(-1000) == 0.0);
	CHECK(Score(2) == Approx(0.8807970779778823));
	CHECK_THROWS(Score(std::numeric_limits<float>::quiet_NaN()));
	CHECK_THROWS(Score(std::numeric_limits<float>::infinity()));
	Batch b;
	b.rows = 3;
	b.row_indices = {0, 2};
	b.sequence_length = 4;
	auto scores = Scores(b, {0, 2}, {2, 1});
	REQUIRE(scores.size() == 3);
	CHECK(*scores[0] == 0.5);
	CHECK_FALSE(scores[1]);
	CHECK(*scores[2] == Approx(Score(2)));
	CHECK_THROWS(Scores(b, {0}, {1, 1}));
	CHECK_THROWS(Scores(b, {0, 2}, {1, 2}));
	b.row_indices = {2, 2};
	CHECK_THROWS(Scores(b, {0, 2}, {2, 1}));
}
TEST_CASE("test/cpp/text_match_null_contract", "[text-match]") {
	duckdb::anofox::UnigramTokenizer unloaded;
	CHECK_FALSE(Encode(unloaded, std::nullopt, "b"));
	CHECK_FALSE(Encode(unloaded, "a", std::nullopt));
	auto b = Prepare(unloaded, {{std::nullopt, "b"}, {"a", std::nullopt}});
	CHECK(b.rows == 2);
	CHECK(b.input_ids.empty());
	auto scores = Scores(b, {}, {0, 1});
	REQUIRE(scores.size() == 2);
	CHECK_FALSE(scores[0]);
	CHECK_FALSE(scores[1]);
	CHECK_THROWS(Encode(unloaded, "", ""));
}
TEST_CASE("test/cpp/text_match_pair_and_batch_contract", "[text-match]") {
	duckdb::anofox::UnigramTokenizer tokenizer;
	REQUIRE(tokenizer.Load(std::string(ANOFOX_TEXT_MATCH_TEST_DATA) + "/contract-tokenizer.json"));
	CHECK(Encode(tokenizer, "a", "bb")->ids == std::vector<int64_t> {0, 4, 2, 2, 5, 5, 2});
	CHECK(Encode(tokenizer, "bb", "a")->ids == std::vector<int64_t> {0, 5, 5, 2, 2, 4, 2});
	CHECK(Encode(tokenizer, "", "")->ids == std::vector<int64_t> {0, 2, 2, 2});
	auto half = Encode(tokenizer, "aaaaaa", "b", 8);
	CHECK(half->ids == std::vector<int64_t> {0, 4, 4, 2, 2, 5, 2});
	CHECK(half->type_ids == std::vector<int64_t>(7, 0));
	CHECK(half->offsets[2] == std::make_pair(size_t(1), size_t(2)));
	CHECK(half->offsets[5] == std::make_pair(size_t(0), size_t(1)));
	CHECK(Encode(tokenizer, "aaaaaa", "b", 8, true, Truncation::LongestFirst)->ids ==
	      std::vector<int64_t> {0, 4, 4, 4, 2, 2, 5, 2});
	CHECK(Encode(tokenizer, "a", "b", 4)->ids == std::vector<int64_t> {0, 2, 2, 2});
	CHECK_THROWS(Encode(tokenizer, "aaa", "b", 8, false));
	CHECK_THROWS(Encode(tokenizer, "a", "b", 3));
	CHECK_THROWS(Encode(tokenizer, "a", "b", 513));
	CHECK_THROWS(Encode(tokenizer, std::string(40000, 'a'), std::string(40000, 'b')));
	CHECK_THROWS(Encode(tokenizer, std::string("\xff", 1), "b"));
	auto batch = Prepare(tokenizer, {{"a", "bb"}, {std::nullopt, "b"}, {"", ""}});
	CHECK(batch.rows == 3);
	CHECK(batch.row_indices == std::vector<size_t> {0, 2});
	CHECK(batch.sequence_length == 7);
	CHECK(batch.input_ids == std::vector<int64_t> {0, 4, 2, 2, 5, 5, 2, 0, 2, 2, 2, 1, 1, 1});
	CHECK(batch.attention_mask == std::vector<int64_t> {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0});
	CHECK(batch.segment_ids == std::vector<int64_t>(14, 0));
}
#include "text_match_runner.hpp"
#include <cstdlib>
TEST_CASE("test/cpp/text_match_ggml_parity", "[text-match][text-match-parity]") {
	auto assets = std::getenv("ANOFOX_TEXT_MATCH_FIXTURES");
	if (!assets) {
		WARN("SKIP BGE-large ggml parity: set ANOFOX_TEXT_MATCH_FIXTURES to the staged model directory");
		return;
	}
	for (size_t batch_size : {size_t(1), size_t(3)}) {
		auto result =
		    match_test::Run(assets, std::string(ANOFOX_TEXT_MATCH_TEST_DATA) + "/bge_large.json", "", batch_size);
		CHECK(result.pairs > 10);
		CHECK(result.rankings >= 2);
		CHECK(result.max_score_error <= 1e-3);
	}
}
TEST_CASE("bench/text/match", "[.][text-match-evaluate]") {
	auto assets = std::getenv("ANOFOX_TEXT_MATCH_FIXTURES");
	auto goldens = std::getenv("ANOFOX_TEXT_MATCH_GOLDENS");
	auto output = std::getenv("ANOFOX_TEXT_MATCH_OUTPUT");
	REQUIRE(assets);
	REQUIRE(goldens);
	REQUIRE(output);
	auto mode = std::getenv("ANOFOX_TEXT_MATCH_MODE");
	auto threads = std::getenv("ANOFOX_TEXT_MATCH_THREADS");
	auto batch = std::getenv("ANOFOX_TEXT_MATCH_BATCH");
	match_test::Run(assets, goldens, output, batch ? std::stoul(batch) : 8, mode ? mode : "f32",
	                threads ? std::stoi(threads) : 4,
	                std::getenv("ANOFOX_TEXT_MATCH_CHECKPOINTS") ? std::getenv("ANOFOX_TEXT_MATCH_CHECKPOINTS") : "");
}
TEST_CASE("bench/text/match_throughput", "[.][text-match-benchmark]") {
	auto assets = std::getenv("ANOFOX_TEXT_MATCH_FIXTURES");
	auto fixture = std::getenv("ANOFOX_TEXT_MATCH_GOLDENS");
	auto output = std::getenv("ANOFOX_TEXT_MATCH_OUTPUT");
	REQUIRE(assets);
	REQUIRE(fixture);
	REQUIRE(output);
	auto mode = std::getenv("ANOFOX_TEXT_MATCH_MODE");
	auto threads = std::getenv("ANOFOX_TEXT_MATCH_THREADS");
	match_test::Benchmark(assets, fixture, output, mode ? mode : "f32", threads ? std::stoi(threads) : 4);
}

TEST_CASE("test/cpp/text_match_checkpoint_contract", "[text-match]") {
	auto root = std::filesystem::temp_directory_path() /
	            ("match-checkpoint-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	std::filesystem::create_directories(root);
	struct Cleanup {
		std::filesystem::path path;
		~Cleanup() {
			std::error_code ec;
			std::filesystem::remove_all(path, ec);
		}
	} cleanup {root};
	auto path = root / "0.json";
	match_test::SaveCheckpoint(path, {"pair"}, {Score(0.25f)}, {0.25});
	auto values = match_test::ReadCheckpoint(path, {"pair"});
	REQUIRE(values.size() == 1);
	CHECK(values[0].first == Score(0.25f));
	CHECK(values[0].second == 0.25);
	CHECK_THROWS(match_test::SaveCheckpoint(path, {"pair"}, {0.5}, {0.0}));
	CHECK_THROWS(match_test::ReadCheckpoint(path, {"wrong"}));
}
