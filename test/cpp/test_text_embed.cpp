#include "catch.hpp"
#include "anofox_text_embed.hpp"
#include <cmath>
#include <limits>
using namespace duckdb::anofox::text_embed;
TEST_CASE("test/cpp/text_embed_contract", "[text-embed]") {
	CHECK(Prefix("", Kind::Passage) == "passage: ");
	CHECK(Prefix("query: Müller", Kind::Query) == "query: query: Müller");
	CHECK(ParseKind("query") == Kind::Query);
	CHECK(ParseKind("passage") == Kind::Passage);
	CHECK(ParseKind("Query") == Kind::Query);
	CHECK_THROWS(Prefix("x", static_cast<Kind>(7)));
	std::vector<std::optional<std::vector<int64_t>>> rows = {
	    {std::vector<int64_t> {0, 5, 2}}, std::nullopt, {std::vector<int64_t> {0, 2}}};
	auto b = Layout(rows, 1);
	CHECK(b.rows == 2);
	CHECK(b.columns == 3);
	CHECK(b.source_rows == std::vector<size_t> {0, 2});
	CHECK(b.input_ids == std::vector<int64_t> {0, 5, 2, 0, 2, 1});
	CHECK(b.attention_mask == std::vector<int64_t> {1, 1, 1, 1, 1, 0});
	CHECK(b.token_type_ids == std::vector<int64_t>(6, 0));
	auto single = Row(b, 1);
	CHECK(single.columns == 2);
	CHECK(single.source_rows == std::vector<size_t> {2});
	CHECK(single.input_ids == std::vector<int64_t> {0, 2});
	CHECK(Layout({std::nullopt}, 1).rows == 0);
	CHECK_THROWS(Layout({std::vector<int64_t> {}}, 1));
	CHECK_THROWS(Layout({std::vector<int64_t>(513, 0)}, 1));
	CHECK_THROWS(Layout({std::vector<int64_t> {-1}}, 1));
	CHECK_THROWS(Row(b, 2));
	std::vector<float> hidden(6 * DIMENSION, 0);
	hidden[0] = 3;
	hidden[DIMENSION] = 3;
	hidden[2 * DIMENSION] = 3;
	hidden[3 * DIMENSION + 1] = 4;
	hidden[4 * DIMENSION + 1] = 4;
	hidden[5 * DIMENSION] = std::numeric_limits<float>::quiet_NaN(); // masked values do not participate
	auto pooled = MeanPool(hidden, b);
	CHECK(pooled[0][0] == 3);
	CHECK(pooled[1][1] == 4);
	CHECK(Normalize(pooled[0])[0] == 1);
	auto restored = Restore(b, {Normalize(pooled[0]), Normalize(pooled[1])}, 3);
	CHECK_FALSE(restored[1].has_value());
	CHECK(restored[2].value()[1] == 1);
	CHECK_THROWS(Normalize(Vector {}));
	auto nan = pooled[0];
	nan[1] = std::numeric_limits<float>::infinity();
	CHECK_THROWS(Normalize(nan));
	CHECK_THROWS(MeanPool({}, b));
	b.attention_mask[0] = 2;
	CHECK_THROWS(MeanPool(hidden, b));
}

#include "text_embed_runner.hpp"
#include <cstdlib>
TEST_CASE("test/cpp/text_embed_ggml_parity", "[text-embed][text-embed-parity]") {
	auto assets = std::getenv("ANOFOX_TEXT_EMBED_FIXTURES");
	if (!assets) {
		WARN("SKIP E5 ggml parity: set ANOFOX_TEXT_EMBED_FIXTURES to staged artifacts");
		return;
	}
	embed_test::Document goldens(std::string(ANOFOX_TEXT_EMBED_TEST_DATA) + "/e5.json");
	REQUIRE(goldens.root()["records"].size() == 18);
	CHECK(embed_test::Run(assets, std::string(ANOFOX_TEXT_EMBED_TEST_DATA) + "/e5.json", "f32", "") >= .999);
	CHECK(embed_test::Run(assets, std::string(ANOFOX_TEXT_EMBED_TEST_DATA) + "/e5.json", "q8", "") >= .995);
}
TEST_CASE("test/cpp/text_embed_batch_invariance", "[text-embed][text-embed-parity]") {
	auto assets = std::getenv("ANOFOX_TEXT_EMBED_FIXTURES");
	if (!assets) {
		WARN("SKIP E5 batch invariance: set ANOFOX_TEXT_EMBED_FIXTURES");
		return;
	}
	for (const auto &mode : {"f32", "q8"}) {
		embed_test::Runner runner(assets, mode);
		const std::string text = "Müller Präzisionsguss GmbH";
		auto alone = runner.Embed({text}, Kind::Passage)[0];
		CHECK(alone.has_value());
		auto mixed = runner.Embed(
		    {"", std::nullopt, text, "A considerably longer material description about stainless steel valves.", text},
		    Kind::Passage);
		CHECK(mixed[2] == alone);
		CHECK(mixed[4] == alone);
		CHECK_FALSE(mixed[1]);
		CHECK(mixed[0].has_value());
		CHECK(mixed[0] != alone);
		CHECK(runner.Embed({text, "a"}, Kind::Passage)[0] == alone);
		CHECK(runner.Embed({text}, Kind::Query)[0] != alone);
		CHECK_FALSE(Tokenize(runner.tokenizer, std::nullopt));
		std::string long_text;
		for (size_t i = 0; i < 600; ++i)
			long_text += "Edelstahl ";
		CHECK(Tokenize(runner.tokenizer, long_text)->size() == 512);
		CHECK(Tokenize(runner.tokenizer, long_text)->back() == 2);
		CHECK_THROWS(Tokenize(runner.tokenizer, long_text, Kind::Passage, false));
	}
}
TEST_CASE("bench/text/embed", "[.][text-embed-evaluate]") {
	auto assets = std::getenv("ANOFOX_TEXT_EMBED_FIXTURES");
	auto goldens = std::getenv("ANOFOX_TEXT_EMBED_GOLDENS");
	auto mode = std::getenv("ANOFOX_TEXT_EMBED_MODE");
	auto output = std::getenv("ANOFOX_TEXT_EMBED_OUTPUT");
	REQUIRE(assets);
	REQUIRE(goldens);
	REQUIRE(mode);
	REQUIRE(output);
	embed_test::Run(assets, goldens, mode, output);
}
TEST_CASE("bench/text/embed_warm", "[.][text-embed-benchmark]") {
	auto assets = std::getenv("ANOFOX_TEXT_EMBED_FIXTURES");
	auto mode = std::getenv("ANOFOX_TEXT_EMBED_MODE");
	REQUIRE(assets);
	REQUIRE(mode);
	embed_test::Runner runner(assets, mode);
	const std::vector<std::optional<std::string>> texts = {"Müller GmbH", "Stainless steel screw M10",
	                                                       "Bitte 12 Pumpen nach München liefern.", ""};
	double seconds = 0;
	for (size_t repeat = 0; repeat < 7; ++repeat) {
		const auto start = std::chrono::steady_clock::now();
		auto result = runner.Embed(texts, Kind::Passage);
		REQUIRE(result.size() == texts.size());
		if (repeat >= 2)
			seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
	}
	std::cout << "BENCHMARK backend=ggml_" << mode << " threads=4 records=20 seconds=" << seconds
	          << " records/s=" << 20 / seconds << std::endl;
}

#include <filesystem>
TEST_CASE("test/cpp/text_embed_tokenization_contract", "[text-embed]") {
	auto path =
	    std::filesystem::temp_directory_path() /
	    ("embed-contract-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".json");
	struct Cleanup {
		std::filesystem::path p;
		~Cleanup() {
			std::error_code e;
			std::filesystem::remove(p, e);
		}
	} cleanup {path};
	{
		std::ofstream out(path);
		out << R"JSON({"post_processor":{"type":"TemplateProcessing","single":[{"SpecialToken":{"id":"<s>","type_id":0}},{"Sequence":{"id":"A","type_id":0}},{"SpecialToken":{"id":"</s>","type_id":0}}],"pair":[],"special_tokens":{"<s>":{"ids":[0]},"</s>":{"ids":[2]}}},"model":{"type":"Unigram","unk_id":3,"vocab":[["<s>",0],["<pad>",0],["</s>",0],["<unk>",0],["query: ",0],["passage: ",0],["a",0]]}})JSON";
	}
	duckdb::anofox::UnigramTokenizer tokenizer;
	CHECK_FALSE(Tokenize(tokenizer, std::nullopt));
	CHECK_THROWS(Tokenize(tokenizer, ""));
	REQUIRE(tokenizer.Load(path.string()));
	CHECK(Tokenize(tokenizer, "", Kind::Query).value() == std::vector<int64_t> {0, 4, 2});
	CHECK(Tokenize(tokenizer, "", Kind::Passage).value() == std::vector<int64_t> {0, 5, 2});
	CHECK(Tokenize(tokenizer, "", Kind::Query, true, 250048, nullptr, false).value() ==
	      std::vector<int64_t> {0, 2});
	CHECK(Tokenize(tokenizer, "a", Kind::Query, true, 250048, nullptr, false) ==
	      Tokenize(tokenizer, "a", Kind::Passage, true, 250048, nullptr, false));
	CHECK(Tokenize(tokenizer, std::string(510, 'a'), Kind::Passage, false, 250048, nullptr, false)->size() == 512);
	CHECK_THROWS(Tokenize(tokenizer, std::string(511, 'a'), Kind::Passage, false, 250048, nullptr, false));
	CHECK(Tokenize(tokenizer, std::string(509, 'a'))->size() == 512);
	CHECK(Tokenize(tokenizer, std::string(509, 'a'), Kind::Passage, false)->size() == 512);
	CHECK(Tokenize(tokenizer, std::string(510, 'a'))->size() == 512);
	CHECK(Tokenize(tokenizer, std::string(510, 'a'))->back() == 2);
	CHECK_THROWS(Tokenize(tokenizer, std::string(510, 'a'), Kind::Passage, false));
	CHECK_THROWS(Tokenize(tokenizer, std::string("\xff", 1)));
	const std::vector<float> table(384, 1);
	CHECK_THROWS_WITH(embed_test::adapter::QuantizeQ6_K(table.data(), 1, 384),
	                  "q6_K requires a nonempty matrix with columns divisible by 256 and a valid element count");
}
TEST_CASE("test/cpp/text_embed_granite_cls", "[text-embed]") {
	const auto &spec = GetModelSpec("granite-embedding-278m-multilingual");
	CHECK(spec.dimension == 768);
	CHECK_FALSE(spec.uses_prefix);
	CHECK(spec.cls_pooling);
	auto batch = Layout({std::vector<int64_t> {0, 2}, std::vector<int64_t> {0, 6, 2}}, 1);
	std::vector<float> hidden(6 * spec.dimension, std::numeric_limits<float>::quiet_NaN());
	std::fill_n(hidden.begin(), spec.dimension, 2.0f);
	std::fill_n(hidden.begin() + 3 * spec.dimension, spec.dimension, 3.0f);
	auto pooled = ClsPool(hidden, batch, spec.dimension);
	CHECK(pooled[0] == Vector(spec.dimension, 2.0f));
	CHECK(pooled[1] == Vector(spec.dimension, 3.0f));
	CHECK_THROWS(ClsPool(hidden, batch, 384));
	hidden[0] = std::numeric_limits<float>::quiet_NaN();
	CHECK_THROWS(ClsPool(hidden, batch, spec.dimension));
}
TEST_CASE("test/cpp/text_embed_native_dynamic_parity", "[text-embed][text-embed-parity]") {
	auto assets = std::getenv("ANOFOX_TEXT_EMBED_FIXTURES");
	if (!assets) {
		WARN("SKIP E5 dynamic batch parity: set ANOFOX_TEXT_EMBED_FIXTURES");
		return;
	}
	embed_test::Document goldens(std::string(ANOFOX_TEXT_EMBED_TEST_DATA) + "/e5.json");
	auto records = goldens.root()["records"];
	for (const auto &mode : {"f32", "q8"}) {
		embed_test::Runner runner(assets, mode);
		std::vector<std::optional<std::string>> texts;
		for (size_t r : {size_t(0), size_t(4), size_t(8)})
			texts.push_back(records[r]["text"].str());
		auto b = runner.Prepare(texts, Kind::Query);
		auto outputs = runner.executor->Run({}, embed_test::Inputs(b));
		auto pooled = MeanPool(outputs.at("hidden").data, b);
		size_t i = 0;
		for (size_t r : {size_t(0), size_t(4), size_t(8)}) {
			CHECK(embed_test::Cosine(Normalize(pooled[i]), records[r]["normalized"].floats()) >=
			      (std::string(mode) == "f32" ? .999 : .995));
			if (std::string(mode) == "f32") {
				const auto expected = records[r]["pooled"].floats();
				double max_error = 0;
				for (size_t d = 0; d < DIMENSION; ++d)
					max_error = std::max(max_error, std::abs(double(pooled[i][d]) - expected[d]));
				CHECK(max_error < 1e-4); // A scaled but directionally correct pool must not pass.
			}
			++i;
		}
		auto baseline = runner.Embed({texts[0]}, Kind::Passage)[0];
		embed_test::Runner single_thread(assets, mode, 1);
		CHECK(single_thread.Embed({texts[0]}, Kind::Passage)[0] == baseline);
	}
}

TEST_CASE("test/cpp/text_embed_buckets", "[text-embed][embed-phase2]") {
	CHECK(BucketLength(1) == 16);
	CHECK(BucketLength(17) == 32);
	CHECK(BucketLength(129) == 256);
	CHECK(BucketLength(512) == 512);
	CHECK_THROWS(BucketLength(513));
	std::vector<std::optional<std::vector<int64_t>>> tokens = {
	    std::vector<int64_t>(18, 2), std::nullopt, std::vector<int64_t>(3, 2), std::vector<int64_t>(511, 2)};
	auto batches = Buckets(tokens, 1);
	REQUIRE(batches.size() == 3);
	CHECK(batches[0].columns == 16);
	CHECK(batches[0].source_rows == std::vector<size_t> {2});
	CHECK(batches[1].columns == 32);
	CHECK(batches[2].columns == 512);
	for (const auto &b : batches)
		CHECK(b.rows * b.columns <= 1024);
	auto many = Buckets(std::vector<std::optional<std::vector<int64_t>>>(65, std::vector<int64_t>(17, 2)), 1);
	CHECK(many.size() == 3);
	CHECK(GetModelSpec("multilingual-e5-small").dimension == 384);
	CHECK_THROWS(GetModelSpec("bert-multi"));
}

#include "duckdb.hpp"
TEST_CASE("test/cpp/text_embed_shared_pool_invariance", "[text-embed][embed-phase2]") {
	auto root = std::getenv("ANOFOX_TEXT_EMBED_FIXTURES");
	if (!root) {
		WARN("SKIP E5 shared-pool invariance: set ANOFOX_TEXT_EMBED_FIXTURES");
		return;
	}
	auto name = std::getenv("ANOFOX_TEXT_EMBED_MODEL");
	const std::string model = name ? name : "multilingual-e5-small";
	duckdb::DuckDB db(nullptr);
	duckdb::Connection c(db);
	std::vector<std::optional<std::string>> texts = {"", std::nullopt, "Müller GmbH", "query: steel screw M10",
	                                                 "Mu\u0308ller 📦 Straße"};
	for (size_t n : {size_t(15), size_t(31), size_t(63), size_t(127), size_t(255), size_t(510), size_t(700)}) {
		std::string text;
		for (size_t j = 0; j < n; ++j)
			text += "steel ";
		texts.push_back(text);
	}
	auto weight_mode = std::getenv("ANOFOX_TEXT_EMBED_MODE");
	double minimum = 1;
	std::vector<std::optional<Vector>> baseline, exact_batch_baseline;
	for (int threads : {1, 4, 8}) {
		REQUIRE(!c.Query("SET threads=" + std::to_string(threads))->HasError());
		duckdb::anofox::TextInterruptScope scope(c.context.get());
		Embedder embed(root, model, weight_mode ? weight_mode : "f32");
		auto single = embed.Embed(texts, Kind::Query, false);
		auto batched = embed.Embed(texts, Kind::Query, true);
        if (exact_batch_baseline.empty()) exact_batch_baseline=batched;
		if (baseline.empty())
			baseline = single;
		auto shuffled = texts;
		std::reverse(shuffled.begin(), shuffled.end());
		auto reversed = embed.Embed(shuffled, Kind::Query, true);
		std::reverse(reversed.begin(), reversed.end());
		for (size_t i = 0; i < texts.size(); ++i) {
			REQUIRE(bool(batched[i]) == bool(texts[i]));
			if (!texts[i])
				continue;
			minimum = std::min({minimum, embed_test::Cosine(*batched[i], *single[i]),
			                    embed_test::Cosine(*batched[i], *baseline[i]),
			                    embed_test::Cosine(*batched[i], *reversed[i])});
			CHECK(embed_test::Cosine(*batched[i], *single[i]) >= .99999);
			CHECK(embed_test::Cosine(*batched[i], *baseline[i]) >= .99999);
			CHECK(embed_test::Cosine(*batched[i], *reversed[i]) >= .99999);
            CHECK(*batched[i] == *reversed[i]);
            CHECK(*batched[i] == *exact_batch_baseline[i]);
		}
		std::vector<std::optional<Vector>> chunked;
		for (size_t i = 0; i < texts.size(); i += 3) {
			auto part =
			    embed.Embed({texts.begin() + i, texts.begin() + std::min(texts.size(), i + 3)}, Kind::Query, true);
			chunked.insert(chunked.end(), part.begin(), part.end());
		}
		for (size_t i = 0; i < texts.size(); ++i)
			if (texts[i])
				CHECK(embed_test::Cosine(*batched[i], *chunked[i]) >= .99999);
		CHECK(embed.Runtime().ExecutionThreadCount() <= threads);
	}
	std::cout.precision(12);
	std::cout << "Batch invariance " << model << " " << (weight_mode ? weight_mode : "f32")
	          << " minimum cosine=" << minimum << std::endl;
}

TEST_CASE("bench/text/embed_phase2", "[.][embed-phase2-evaluate]") {
	auto assets = std::getenv("ANOFOX_TEXT_EMBED_FIXTURES"), input = std::getenv("ANOFOX_TEXT_EMBED_GOLDENS"),
	     name = std::getenv("ANOFOX_TEXT_EMBED_MODEL"), mode = std::getenv("ANOFOX_TEXT_EMBED_MODE"),
	     output = std::getenv("ANOFOX_TEXT_EMBED_OUTPUT");
	REQUIRE(assets);
	REQUIRE(input);
	REQUIRE(name);
	REQUIRE(mode);
	REQUIRE(output);
	embed_test::Document goldens(input);
	auto records = goldens.root()["records"];
	duckdb::DuckDB db(nullptr);
	duckdb::Connection c(db);
	REQUIRE(!c.Query("SET threads=4")->HasError());
	duckdb::anofox::TextInterruptScope scope(c.context.get());
	Embedder embed(assets, name, mode);
	std::vector<std::optional<Vector>> vectors(records.size());
	for (auto kind : {Kind::Query, Kind::Passage}) {
		std::vector<std::optional<std::string>> texts;
		std::vector<size_t> indices;
		for (size_t r = 0; r < records.size(); ++r)
			if (ParseKind(records[r]["kind"].str()) == kind) {
				auto rec = records[r];
				auto text = rec["text"].str();
				REQUIRE(Tokenize(embed.Tokenizer(), text, kind, true, embed.Spec().vocabulary_rows, nullptr,
				                 embed.Spec().uses_prefix).value() ==
				        rec["ids"].ints());
				texts.push_back(text);
				indices.push_back(r);
			}
		auto values = embed.Embed(texts, kind);
		for (size_t i = 0; i < indices.size(); ++i)
			vectors[indices[i]] = std::move(values[i]);
	}
	std::ofstream out(output);
	REQUIRE(out.good());
	out.precision(12);
	out << "{\"records\":[";
	double minimum = 1;
	for (size_t r = 0; r < records.size(); ++r) {
		REQUIRE(vectors[r]);
		auto cosine = embed_test::Cosine(*vectors[r], records[r]["normalized"].floats());
		minimum = std::min(minimum, cosine);
		// Preserve every prediction on a parity failure; a one-shot evaluation must remain reportable.
		CHECK(cosine >= (std::string(mode) == "f32" || embed.Spec().cls_pooling ? .999 : .995));
		if (r)
			out << ",";
		out << "{\"record_id\":" << embed_test::Quote(records[r]["record_id"].str()) << ",\"normalized\":";
		embed_test::WriteVector(out, *vectors[r]);
		out << "}";
	}
	out << "],\"minimum_cosine\":" << minimum << "}\n";
	std::cout << "Phase2 " << name << " " << mode << " records=" << records.size() << " cosine=" << minimum
	          << std::endl;
}

TEST_CASE("bench/text/embed_once_shard", "[.][embed-once-shard]") {
	auto assets = std::getenv("ANOFOX_TEXT_EMBED_FIXTURES"), input = std::getenv("ANOFOX_TEXT_EMBED_GOLDENS"),
	     name = std::getenv("ANOFOX_TEXT_EMBED_MODEL"), mode = std::getenv("ANOFOX_TEXT_EMBED_MODE"),
	     output = std::getenv("ANOFOX_TEXT_EMBED_OUTPUT");
	REQUIRE(assets); REQUIRE(input); REQUIRE(name); REQUIRE(mode); REQUIRE(output);
	REQUIRE_FALSE(std::filesystem::exists(output));
	embed_test::Document document(input);
	auto records = document.root()["records"];
	duckdb::DuckDB db(nullptr);
	duckdb::Connection connection(db);
	REQUIRE(!connection.Query("SET threads=4")->HasError());
	duckdb::anofox::TextInterruptScope scope(connection.context.get());
	Embedder embed(assets, name, mode);
	std::vector<std::optional<Vector>> vectors(records.size());
	for (auto kind : {Kind::Query, Kind::Passage}) {
		std::vector<std::optional<std::string>> texts;
		std::vector<size_t> indices;
		for (size_t r = 0; r < records.size(); ++r) {
			if (ParseKind(records[r]["kind"].str()) == kind) {
				texts.push_back(records[r]["text"].str());
				indices.push_back(r);
			}
		}
		auto values = embed.Embed(texts, kind);
		for (size_t i = 0; i < indices.size(); ++i) vectors[indices[i]] = std::move(values[i]);
	}
	std::ofstream out(output);
	REQUIRE(out.good());
	out.precision(12);
	out << "{\"records\":[";
	for (size_t r = 0; r < records.size(); ++r) {
		REQUIRE(vectors[r]);
		if (r) out << ",";
		out << "{\"record_id\":" << embed_test::Quote(records[r]["record_id"].str()) << ",\"normalized\":";
		embed_test::WriteVector(out, *vectors[r]);
		auto ids = Tokenize(embed.Tokenizer(), records[r]["text"].str(), ParseKind(records[r]["kind"].str()),
		                    true, embed.Spec().vocabulary_rows, nullptr, embed.Spec().uses_prefix).value();
		out << ",\"ids\":[";
		for (size_t i = 0; i < ids.size(); ++i) { if (i) out << ","; out << ids[i]; }
		out << "]}";
	}
	out << "]}\n";
	out.close();
	REQUIRE(out.good());
}

TEST_CASE("bench/text/embed_buckets", "[.][embed-phase2-benchmark]") {
	auto assets = std::getenv("ANOFOX_TEXT_EMBED_FIXTURES"), name = std::getenv("ANOFOX_TEXT_EMBED_MODEL"),
	     requested = std::getenv("ANOFOX_TEXT_EMBED_THREADS"),
	     composition = std::getenv("ANOFOX_TEXT_EMBED_COMPOSITION");
	REQUIRE(assets);
	REQUIRE(name);
	REQUIRE(requested);
	REQUIRE(composition);
	const bool bucketed = std::string(composition) == "bucketed";
	std::vector<std::optional<std::string>> texts;
	for (size_t i = 0; i < 64; ++i) {
		std::string text = i % 2 ? "Stainless steel screw M10 " : "Edelstahl Schraube M10 ";
		for (size_t j = 0; j < i % 8; ++j)
			text += "Werkstoff corrosion resistant ";
		texts.emplace_back(text);
	}
	duckdb::DuckDB db(nullptr);
	duckdb::Connection c(db);
	REQUIRE(!c.Query("SET threads=" + std::string(requested))->HasError());
	duckdb::anofox::TextInterruptScope scope(c.context.get());
	Embedder embed(assets, name);
	double seconds = 0;
	for (int repeat = 0; repeat < 5; ++repeat) {
		const auto start = std::chrono::steady_clock::now();
		auto vectors = embed.Embed(texts, Kind::Passage, bucketed);
		if (repeat >= 2)
			seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
		REQUIRE(vectors.size() == texts.size());
	}
	std::cout << "BENCHMARK requested_threads=" << requested
	          << " execution_threads=" << embed.Runtime().ExecutionThreadCount() << " composition=" << composition
	          << " seconds=" << seconds << " records/s=" << 192 / seconds << std::endl;
}

TEST_CASE("test/cpp/text_embed_byte_limit", "[text-embed][embed-review]") {
    for (const std::string unit : {std::string("ü"),std::string("📦")}) {
        std::string text;
        while(text.size()<MAX_INPUT_BYTES+4)text+=unit;
        for (auto kind : {Kind::Query,Kind::Passage}) {
            bool truncated=false;
            auto value=BoundedPrefix(text,kind,true,truncated);
            CHECK(truncated);CHECK(value.size()<=MAX_INPUT_BYTES);
            CHECK((value.size()-Prefix("",kind).size())%unit.size()==0);
            CHECK_THROWS(BoundedPrefix(text,kind,false,truncated));
            auto exact=text.substr(0,MAX_INPUT_BYTES-Prefix("",kind).size());
            // Construct a complete-codepoint boundary at or immediately below the cap.
            exact.resize(exact.size()-exact.size()%unit.size());
            CHECK(BoundedPrefix(exact,kind,false,truncated)==Prefix(exact,kind));
            CHECK_FALSE(truncated);
        }
    }
}

#include <future>
#include <atomic>
TEST_CASE("test/cpp/text_embed_cold_load_interrupt", "[text-embed][embed-review]") {
    duckdb::DuckDB db(nullptr);
    duckdb::Connection waiting(db);
    auto metadata=*duckdb::anofox::FindTextModel("multilingual-e5-small");
    metadata.name="embed-cold-interrupt-test";
    std::promise<void> entered,release;
    auto released=release.get_future();
    auto first=std::async(std::launch::async,[&] {
        AcquireEmbedder(metadata,[&] { entered.set_value();released.wait();return std::shared_ptr<Embedder>(); });
    });
    entered.get_future().wait();
    std::atomic<bool> second_entered {false};
    auto second=std::async(std::launch::async,[&] {
        duckdb::anofox::TextInterruptScope scope(waiting.context.get());
        second_entered=true;
        try { AcquireEmbedder(metadata,[]{ return std::shared_ptr<Embedder>(); }); }
        catch(const duckdb::InterruptException &) { return true; }
        return false;
    });
    while(!second_entered)std::this_thread::yield();
    waiting.Interrupt();
    const auto ready=second.wait_for(std::chrono::seconds(2));
    release.set_value(); // Always unblock the loader, including a failed assertion.
    first.get();
    CHECK(ready==std::future_status::ready);
    CHECK(second.get());
}
