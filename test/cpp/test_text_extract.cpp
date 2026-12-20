#include "catch.hpp"
#include "anofox_text_extract.hpp"
#include <cmath>
using namespace duckdb::anofox::text_extract;
TEST_CASE("test/cpp/text_extract_unit_period", "[text-extract][unit-period]") {
	auto end = [](const std::string &text, size_t start, size_t stop, bool enabled = true,
	              const std::string &label = "unit") {
		auto result = Postprocess(text, {{label, start, stop, .75f}}, enabled);
		REQUIRE(result.size() == 1);
		CHECK(result[0].start == start);
		CHECK(result[0].score == .75f);
		return result[0].end;
	};
	CHECK(end("3 Stk. verzinkt", 2, 5) == 6);
	CHECK(end("3 PCS. remaining", 2, 5) == 6);
	CHECK(end("3 St. 20 mm", 2, 4) == 5);
	CHECK(end("3 pkg., blue", 2, 5) == 6);
	CHECK(end("3 Stk. überzogen", 2, 5) == 6);
	CHECK(end("3 Stk.\u00a0verzinkt", 2, 5) == 6);
	CHECK(end("3 ſt. verzinkt", 2, 5) == 6); // Unicode case-fold, not just lowercase.
	CHECK(end("3 Stk.", 2, 5) == 6); // Written abbreviation keeps its sentence-final period.
	CHECK(end("3 Stk. Schrauben", 2, 5) == 6);
	CHECK(end("3 Stk. Next sentence.", 2, 5) == 6);
	CHECK(end("3 Stk.\nverzinkt", 2, 5) == 6);
	CHECK(end("3 Stk.\r\nverzinkt", 2, 5) == 6);
	CHECK(end("3 Stk.\u2028verzinkt", 2, 5) == 6);
	CHECK(end("3 Stk... verzinkt", 2, 5) == 6); // Consume exactly one existing period.
	CHECK(end("https://pc.example", 8, 10, true, "url") == 10);
	CHECK(end("pc.example", 0, 2, true, "url") == 2);
	CHECK(end("3.5 kg", 0, 1, true, "quantity") == 1);
	CHECK(end("3 kg. remaining", 2, 4) == 4); // SI symbols are not abbreviations.
	CHECK(end("3 pcs. remaining", 2, 5, false) == 5);
	CHECK(end("3 pcs. remaining", 2, 5, true, "product") == 5);
	CHECK(end("3 pcs. remaining", 2, 6) == 6); // Already includes its period.
	CHECK(end("3 pcs remaining", 2, 5) == 5); // Never manufacture punctuation.
	CHECK(end("3 mm.", 2, 4) == 4);
}
TEST_CASE("test/cpp/text_extract_labels", "[text-extract]") {
	CHECK(Labels({"city", "City", "city"}) == std::vector<std::string> {"city", "City"});
	CHECK_THROWS(Labels({}));
	CHECK_THROWS(Labels({""}));
	CHECK(Labels(std::vector<std::string>(33, "city")).size() == 1);
	std::vector<std::string> too_many;
	for (size_t i = 0; i < 33; ++i)
		too_many.push_back(std::to_string(i));
	CHECK_THROWS(Labels(too_many));
}
TEST_CASE("test/cpp/text_extract_words", "[text-extract]") {
	auto words = SplitWords("📦 Größe 3 Stk. DN-50 Mu\u0308ller");
	REQUIRE(words.size() == 8);
	CHECK(words[1].text == "größe");
	CHECK(words[1].start == 5);
	CHECK(words[1].end == 12);
	CHECK(words[4].text == ".");
	CHECK(words[5].text == "dn-50");
	CHECK(words.back().start == words.back().end);
	CHECK(SplitWords("İ")[0].text == "i\u0307");
	CHECK(SplitWords("ΟΣ")[0].text == "ος");
	CHECK(SplitWords("https://x.de/a @foo a+b@x.de ²Ⅳ").size() == 5);
	CHECK_THROWS(SplitWords(std::string("\xff", 1)));
}
TEST_CASE("test/cpp/text_extract_candidates", "[text-extract]") {
	CHECK(SpanIndices(2, 3) == std::vector<int64_t> {0, 0, 0, 1, 0, 1, 1, 1, 1, 1, 1, 1});
	CHECK_THROWS(SpanIndices(0));
	CHECK_THROWS(SpanIndices(2, 0));
}
TEST_CASE("test/cpp/text_extract_decode_and_merge", "[text-extract]") {
	Window w;
	w.labels = {"a", "b"};
	w.words = {{"aa", 0, 2}, {"bb", 3, 5}};
	w.byte_offset = 10;
	std::vector<float> logits(2 * 2 * MAX_WIDTH, -20);
	logits[0] = 2;
	logits[1] = 3;             // same-label longer span wins
	logits[2] = 20;            // invalid width must be ignored
	logits[2 * MAX_WIDTH] = 1; // different labels may overlap
	auto spans = Decode(w, logits, {-1, 1});
	REQUIRE(spans.size() == 2);
	CHECK(spans[0].start == 10);
	CHECK(spans[1].end == 15);
	CHECK(Decode(w, logits, {1, 1}).empty()); // argmax ties choose zero
	CHECK_THROWS(Decode(w, {}, {0, 1}));
	CHECK_THROWS(Decode(w, logits, {0, 1}, -1));
	auto merged = Merge({{"a", 10, 15, .9f}, {"a", 10, 15, .8f}, {"a", 14, 20, .7f}, {"b", 14, 20, .6f}});
	REQUIRE(merged.size() == 2);
	CHECK(merged[0].end == 15);
	CHECK(Merge({{"a", 0, 2, .8f}, {"a", 0, 1, .8f}})[0].end == 1);
}

#include "yyjson.hpp"
#include <cstdlib>
#include <fstream>
#include <filesystem>
using namespace duckdb_yyjson;
TEST_CASE("test/cpp/text_extract_golden_prepost", "[text-extract][text-extract-goldens]") {
	const auto assets = std::getenv("ANOFOX_TEXT_EXTRACT_FIXTURES");
	if (!assets) {
		WARN("SKIP GLiNER2 tokenizer goldens: set ANOFOX_TEXT_EXTRACT_FIXTURES to the staged model directory");
		return;
	}
	duckdb::anofox::UnigramTokenizer tokenizer;
	REQUIRE(tokenizer.Load(std::string(assets) + "/tokenizer.json"));
	const auto path = std::filesystem::path(ANOFOX_TEXT_EXTRACT_TEST_DATA) / "gliner2.json";
	std::ifstream f(path);
	REQUIRE(f.good());
	std::string data((std::istreambuf_iterator<char>(f)), {});
	std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(yyjson_read(data.data(), data.size(), 0),
	                                                            yyjson_doc_free);
	REQUIRE(doc);
	auto records = yyjson_obj_get(yyjson_doc_get_root(doc.get()), "records");
	REQUIRE(yyjson_arr_size(records) == 8);
	auto strings = [](yyjson_val *array) {
		std::vector<std::string> out;
		for (size_t i = 0; i < yyjson_arr_size(array); ++i)
			out.emplace_back(yyjson_get_str(yyjson_arr_get(array, i)));
		return out;
	};
	auto floats = [](yyjson_val *array) {
		std::vector<float> out;
		for (size_t i = 0; i < yyjson_arr_size(array); ++i)
			out.push_back(float(yyjson_get_num(yyjson_arr_get(array, i))));
		return out;
	};
	for (size_t r = 0; r < yyjson_arr_size(records); ++r) {
		auto rec = yyjson_arr_get(records, r);
		INFO(yyjson_get_str(yyjson_obj_get(rec, "record_id")));
		auto windows =
		    Windows(tokenizer, yyjson_get_str(yyjson_obj_get(rec, "text")), strings(yyjson_obj_get(rec, "labels")));
		auto expected = yyjson_obj_get(rec, "windows");
		REQUIRE(windows.size() == yyjson_arr_size(expected));
		for (size_t i = 0; i < windows.size(); ++i) {
			const auto &w = windows[i];
			auto e = yyjson_arr_get(expected, i);
			auto inputs = yyjson_obj_get(e, "inputs");
			auto check = [&](const char *name, const std::vector<int64_t> &actual) {
				INFO(name);
				auto values = yyjson_obj_get(yyjson_obj_get(inputs, name), "data");
				REQUIRE(actual.size() == yyjson_arr_size(values));
				for (size_t j = 0; j < actual.size(); ++j)
					REQUIRE(actual[j] == yyjson_get_sint(yyjson_arr_get(values, j)));
			};
			check("input_ids", w.input_ids);
			check("attention_mask", w.attention_mask);
			check("word_indices", w.word_indices);
			check("schema_indices", w.schema_indices);
			check("span_indices", w.span_indices);
			auto words = strings(yyjson_obj_get(e, "words"));
			REQUIRE(w.words.size() == words.size());
			for (size_t j = 0; j < words.size(); ++j) {
				CHECK(w.words[j].text == words[j]);
				auto offsets = yyjson_arr_get(yyjson_obj_get(e, "word_offsets"), j);
				CHECK(w.words[j].start == yyjson_get_uint(yyjson_arr_get(offsets, 0)));
				CHECK(w.words[j].end == yyjson_get_uint(yyjson_arr_get(offsets, 1)));
			}
			auto spans = Decode(w, floats(yyjson_obj_get(e, "logits")), floats(yyjson_obj_get(e, "counts")));
			auto decoded = yyjson_obj_get(e, "decoded");
			REQUIRE(spans.size() == yyjson_arr_size(decoded));
			for (size_t j = 0; j < spans.size(); ++j) {
				auto s = yyjson_arr_get(decoded, j);
				CHECK(spans[j].label == yyjson_get_str(yyjson_obj_get(s, "label")));
				CHECK(spans[j].start == yyjson_get_uint(yyjson_obj_get(s, "start")));
				CHECK(spans[j].end == yyjson_get_uint(yyjson_obj_get(s, "end")));
				CHECK(spans[j].score == Approx(yyjson_get_num(yyjson_obj_get(s, "score"))).margin(1e-6));
			}
		}
	}
}

#include "text_extract_runner.hpp"
TEST_CASE("test/cpp/text_extract_ggml_parity", "[text-extract][text-extract-parity]") {
	const auto assets = std::getenv("ANOFOX_TEXT_EXTRACT_FIXTURES");
	if (!assets) {
		WARN("SKIP GLiNER2 ggml parity: set ANOFOX_TEXT_EXTRACT_FIXTURES to the staged model directory");
		return;
	}
	auto result =
	    extract_test::Run(assets, std::string(ANOFOX_TEXT_EXTRACT_TEST_DATA) + "/gliner2.json", "f32", "", true);
	CHECK(result.notes == 8);
	CHECK(result.probability_error <= 1e-4);
	CHECK(result.identical == result.windows);
}
TEST_CASE("bench/text/extract", "[.][text-extract-evaluate]") {
	auto assets = std::getenv("ANOFOX_TEXT_EXTRACT_FIXTURES");
	auto goldens = std::getenv("ANOFOX_TEXT_EXTRACT_GOLDENS");
	auto output = std::getenv("ANOFOX_TEXT_EXTRACT_OUTPUT");
	auto mode = std::getenv("ANOFOX_TEXT_EXTRACT_MODE");
	REQUIRE(assets);
	REQUIRE(goldens);
	REQUIRE(output);
	REQUIRE(mode);
	auto rule = std::getenv("ANOFOX_TEXT_EXTRACT_UNIT_PERIODS");
	extract_test::Run(assets, goldens, mode, output, std::string(mode) == "f32", rule && std::string(rule) == "1");
}

TEST_CASE("test/cpp/text_extract_prompt_and_window_contract", "[text-extract]") {
	auto path =
	    std::filesystem::temp_directory_path() /
	    ("extract-contract-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".json");
	struct Cleanup {
		std::filesystem::path p;
		~Cleanup() {
			std::error_code e;
			std::filesystem::remove(p, e);
		}
	} cleanup {path};
	{
		std::ofstream f(path);
		f << R"JSON({"added_tokens":[{"id":6,"content":"[P]","normalized":false},{"id":7,"content":"[E]","normalized":false},{"id":8,"content":"[SEP_TEXT]","normalized":false}],"post_processor":{"type":"TemplateProcessing","single":[{"SpecialToken":{"id":"[CLS]","type_id":0}},{"Sequence":{"id":"A","type_id":0}},{"SpecialToken":{"id":"[SEP]","type_id":0}}],"pair":[],"special_tokens":{"[CLS]":{"ids":[1]},"[SEP]":{"ids":[2]}}},"model":{"type":"Unigram","unk_id":0,"vocab":[["<unk>",0],["[CLS]",0],["[SEP]",0],["(",0],[")",0],["a",0]]}})JSON";
	}
	duckdb::anofox::UnigramTokenizer tokenizer;
	REQUIRE(tokenizer.Load(path.string()));
	auto prompt = Prepare(tokenizer, "a", {"a", "a"});
	CHECK(prompt.labels == std::vector<std::string> {"a"});
	CHECK(prompt.input_ids == std::vector<int64_t> {3, 6, 0, 3, 7, 5, 4, 4, 8, 5, 0});
	CHECK(prompt.schema_indices == std::vector<int64_t> {1, 4});
	CHECK(prompt.word_indices == std::vector<int64_t> {9, 10});
	CHECK(Decode(Prepare(tokenizer, "", {"a"}), std::vector<float>(MAX_WIDTH, 20), {0, 1}).empty());
	std::string text;
	for (size_t i = 0; i < 80; ++i)
		text += "a ";
	auto windows = Windows(tokenizer, text, {"a"}, 32, 8);
	REQUIRE(windows.size() > 1);
	for (const auto &w : windows)
		CHECK(w.input_ids.size() <= 32);
	// Every max-width span, including all cuts, is fully present in a window.
	for (size_t i = 0; i <= 72; ++i) {
		size_t start = i * 2, end = (i + 7) * 2 + 1;
		CHECK(std::any_of(windows.begin(), windows.end(), [&](const Window &w) {
			return w.byte_offset <= start && w.byte_offset + w.text.size() >= end;
		}));
	}
	CHECK_THROWS(Windows(tokenizer, text, {"a"}, 12, 8));
	CHECK_THROWS(Windows(tokenizer, text, {"a"}, 32, 32));
	auto nfd = SplitWords("Mu\u0308ller 📦!");
	CHECK(nfd[0].end == 8);
	CHECK(nfd[1].start == 9);
	CHECK(nfd[1].end == 13);
}

TEST_CASE("bench/text/extract_warm", "[.][text-extract-benchmark]") {
	const auto assets = std::getenv("ANOFOX_TEXT_EXTRACT_FIXTURES");
	const auto mode = std::getenv("ANOFOX_TEXT_EXTRACT_MODE");
	REQUIRE(assets);
	REQUIRE(mode);
	using namespace extract_test;
	std::string directory = assets, format = mode;
	Document mapping(directory + "/" + format + ".map.json");
	Weights weights(directory + "/" + format + ".safetensors");
	auto graph = ::anofox::onnxread::ParseModelFile(directory + "/graph.onnx");
	adapter::GgmlExecutorConfig config;
	config.threads = 4;
	config.weight_type = format == "q8" ? adapter::WeightType::Q8_0 : adapter::WeightType::F32;
	config.gather_weight_type = config.weight_type;
	config.weights = [&](const std::string &n, const std::vector<int64_t> &d) {
		return weights.Get(n, d, mapping.root());
	};
	adapter::GgmlExecutor executor(graph, config);
	executor.PreloadWeights();
	duckdb::anofox::UnigramTokenizer tokenizer;
	REQUIRE(tokenizer.Load(directory + "/tokenizer.json"));
	Document goldens(std::string(ANOFOX_TEXT_EXTRACT_TEST_DATA) + "/gliner2.json");
	auto records = goldens.root()["records"];
	double seconds = 0;
	size_t notes = 0;
	for (size_t r = 0; r < records.size(); ++r) {
		auto text = records[r]["text"].str();
		auto labels = records[r]["labels"].strings();
		for (size_t repeat = 0; repeat < 7; ++repeat) {
			auto start = std::chrono::steady_clock::now();
			std::vector<Span> spans;
			for (const auto &w : Windows(tokenizer, text, labels)) {
				auto values = executor.Run({}, Inputs(w));
				auto decoded = Decode(w, values.at("logits").data, values.at("counts").data);
				spans.insert(spans.end(), decoded.begin(), decoded.end());
			}
			auto merged = Merge(std::move(spans));
			if (repeat >= 2) {
				seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
				++notes;
			}
		}
	}
	std::cout << "BENCHMARK backend=ggml_" << format << " threads=4 notes=" << notes << " seconds=" << seconds
	          << " notes/s=" << notes / seconds << std::endl;
}

TEST_CASE("test/cpp/text_extract_synthetic_period_in_url", "[text-extract]") {
	// Upstream normalizes BEFORE regex splitting: URL regex consumes the period.
	auto words = SplitWords("https://example.org");
	REQUIRE(words.size() == 1);
	CHECK(words[0].text == "https://example.org.");
	CHECK(words[0].start == 0);
	CHECK(words[0].end == 19);
}

TEST_CASE("test/cpp/text_extract_dynamic_parity", "[text-extract][text-extract-parity]") {
	const auto assets = std::getenv("ANOFOX_TEXT_EXTRACT_FIXTURES");
	if (!assets) {
		WARN("SKIP GLiNER2 dynamic-label parity: set ANOFOX_TEXT_EXTRACT_FIXTURES");
		return;
	}
	auto result =
	    extract_test::Run(assets, std::string(ANOFOX_TEXT_EXTRACT_TEST_DATA) + "/dynamic.json", "f32", "", true);
	CHECK(result.notes == 3);
	CHECK(result.identical == result.windows);
	CHECK(result.probability_error <= 1e-4);
}

TEST_CASE("test/cpp/text_extract_merge_partition_and_cache_floor", "[text-extract]") {
	// Per-label partitioned Merge matches confidence-first non-overlap within each label,
	// allows cross-label overlaps, breaks ties by (start, end, label), and sorts by Position.
	std::vector<Span> input {
	    {"product", 10, 20, 0.90f},
	    {"product", 15, 25, 0.85f}, // overlaps product [10,20) -> dropped
	    {"unit", 15, 25, 0.85f},    // different label -> kept
	    {"product", 20, 28, 0.80f}, // adjacent, non-overlapping -> kept
	    {"product", 0, 5, 0.70f},
	    {"product", 0, 4, 0.70f},   // tie -> shorter end wins
	    {"unit", 10, 12, 0.005f},   // below CACHE_MIN_THRESHOLD (0.01f)
	};
	auto merged = Merge(input);
	REQUIRE(merged.size() == 5);
	CHECK(merged[0].label == "product");
	CHECK(merged[0].start == 0);
	CHECK(merged[0].end == 4);
	CHECK(merged[1].label == "unit");
	CHECK(merged[1].start == 10);
	CHECK(merged[1].end == 12);
	CHECK(merged[2].label == "product");
	CHECK(merged[2].start == 10);
	CHECK(merged[2].end == 20);
	CHECK(merged[3].label == "unit");
	CHECK(merged[3].start == 15);
	CHECK(merged[3].end == 25);
	CHECK(merged[4].label == "product");
	CHECK(merged[4].start == 20);
	CHECK(merged[4].end == 28);

	// Filtering Decode(..., CACHE_MIN_THRESHOLD) at 0.5f matches Decode(..., 0.5f).
	Window w;
	w.labels = {"product", "unit"};
	w.words = {{"bolts", 0, 5}, {"pcs", 6, 9}};
	std::vector<float> logits(2 * 2 * MAX_WIDTH, -10.0f);
	logits[0] = 1.5f;             // product "bolts" ~0.82
	logits[1] = 0.2f;             // product "bolts pcs" ~0.55 (overlaps, lower)
	logits[2 * MAX_WIDTH + 0] = -3.0f; // unit "bolts" ~0.047 (above 0.01, below 0.5)
	logits[2 * MAX_WIDTH + 1] = -8.0f; // unit "bolts pcs" ~0.0003 (below 0.01)
	logits[3 * MAX_WIDTH + 0] = 2.0f;  // unit "pcs" ~0.88
	auto at_floor = Decode(w, logits, {-1.0f, 1.0f}, CACHE_MIN_THRESHOLD);
	at_floor.erase(std::remove_if(at_floor.begin(), at_floor.end(),
	                              [](const Span &s) { return s.score < 0.5f; }),
	               at_floor.end());
	auto direct = Decode(w, logits, {-1.0f, 1.0f}, 0.5f);
	REQUIRE(at_floor.size() == direct.size());
	for (size_t i = 0; i < direct.size(); ++i) {
		CHECK(at_floor[i].label == direct[i].label);
		CHECK(at_floor[i].start == direct[i].start);
		CHECK(at_floor[i].end == direct[i].end);
		CHECK(at_floor[i].score == direct[i].score);
	}
}
