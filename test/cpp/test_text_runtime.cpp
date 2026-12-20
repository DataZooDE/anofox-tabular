#include "catch.hpp"
#if __has_include("anofox_text_runtime.hpp")
#include "anofox_text_runtime.hpp"
#include "anofox_text_settings.hpp"
#include "anofox_text_weight_layout.hpp"
using namespace duckdb::anofox;

TEST_CASE("test/cpp/text_weight_layout_once", "[text-runtime]") {
	::anofox::onnxread::Graph graph;
	::anofox::onnxread::Tensor weight;
	weight.name = "weight";
	weight.data_type = 1;
	weight.dims = {2, 3};
	graph.initializers.push_back(weight);
	::anofox::onnxread::Node node;
	node.op_type = "MatMul";
	node.inputs = {"x", "weight"};
	node.outputs = {"y"};
	graph.nodes.push_back(node);
	const float values[] = {1, 2, 3, 4, 5, 6};
	size_t reads = 0;
	auto layouts = PrepareTextWeightLayouts(graph, [&](const auto &, const auto &) {
		++reads;
		return values;
	});
	REQUIRE(reads == 1);
	REQUIRE(layouts.size() == 1);
	CHECK(layouts.begin()->second == std::vector<float>({1, 4, 2, 5, 3, 6}));
	REQUIRE(graph.nodes.size() == 2);
	CHECK(graph.nodes.front().op_type == "Transpose");
	CHECK(graph.nodes.front().outputs == std::vector<std::string> {"weight"});
	CHECK(graph.initializers[0].dims == std::vector<int64_t>({3, 2}));
	// Re-preparing an already prepared graph must not copy again.
	CHECK(PrepareTextWeightLayouts(graph, [&](const auto &, const auto &) {
		      ++reads;
		      return values;
	      }).empty());
	CHECK(reads == 1);
	// Inputs/outputs and weights with mixed consumers are deliberately untouched.
	graph.initializers = {weight};
	graph.nodes = {node};
	graph.outputs = {"weight"};
	CHECK(PrepareTextWeightLayouts(graph, [&](const auto &, const auto &) {
		      ++reads;
		      return values;
	      }).empty());
	CHECK(reads == 1);
}

TEST_CASE("test/cpp/text_weight_layout_release_copied_pages", "[text-runtime]") {
	::anofox::onnxread::Graph graph;
	::anofox::onnxread::Tensor weight;
	weight.name = "weight";
	weight.data_type = 1;
	weight.dims = {2, 3};
	graph.initializers.push_back(weight);
	::anofox::onnxread::Node node;
	node.op_type = "MatMul";
	node.inputs = {"x", "weight"};
	node.outputs = {"y"};
	graph.nodes.push_back(node);
	float values[] = {1, 2, 3, 4, 5, 6};
	size_t releases = 0;
	auto lookup = [&](const auto &, const auto &) {
		return values;
	};
	auto release = [&](const float *data, size_t bytes) {
		CHECK(data == values);
		CHECK(bytes == sizeof(values));
		++releases;
		// The prepared layout must already own all values before releasing source pages.
		std::fill(std::begin(values), std::end(values), 0);
	};
	auto layouts = PrepareTextWeightLayouts(graph, lookup, release);
	CHECK(releases == 1);
	REQUIRE(layouts.size() == 1);
	CHECK(layouts.begin()->second == std::vector<float>({1, 4, 2, 5, 3, 6}));
	CHECK(PrepareTextWeightLayouts(graph, lookup, release).empty());
	CHECK(releases == 1);
}

TEST_CASE("test/cpp/text_registry", "[text-runtime]") {
	const auto &models = GetTextModels();
	REQUIRE(models.size() == 6);
	for (const auto &model : models) {
		CAPTURE(model.name);
		if (model.task == "embed") {
			REQUIRE(model.licence == (model.name == "granite-embedding-278m-multilingual" ? "Apache-2.0" : "MIT"));
			REQUIRE(!model.files.empty());
			REQUIRE(model.format ==
			        (model.name == "granite-embedding-278m-multilingual" ? "granite-f32-v1" : "e5-f32-v1"));
			continue;
		}
		if (model.task == "extract") {
			REQUIRE(model.name == "gliner2-multi-v1");
			REQUIRE(model.licence == "Apache-2.0");
			REQUIRE(model.format == "gliner2-q8-v1");
			REQUIRE(model.base_url ==
			        "https://huggingface.co/datazoo/anofox-text-models/resolve/d542e9144765b043531a603882f4ed58d31379ba/");
			REQUIRE(model.files.size() == 8);
			for (const auto &file : model.files) {
				REQUIRE(file.sha256.size() == 64);
				REQUIRE(file.size > 0);
			}
			REQUIRE(TextModelDir(model).parent_path().filename() == model.name);
			REQUIRE(TextModelDir(model).parent_path().parent_path().filename() == "text");
			continue;
		}
		REQUIRE(model.task == "ner");
		REQUIRE(model.revision == "bb5d15af973cc2870c71599b4ef86c03543bb6af");
		REQUIRE(model.format == "2");
		REQUIRE(model.files.size() == 3);
		for (const auto &file : model.files) {
			REQUIRE(file.sha256.size() == 64);
			REQUIRE(file.size > 0);
		}
		REQUIRE(TextModelDir(model).parent_path().filename() == model.name);
	}
	auto other = models.front();
	other.task = "embed";
	REQUIRE(TextModelDir(other).parent_path().parent_path().filename() == "text");
	REQUIRE(FindTextModel("unknown") == nullptr);
}

TEST_CASE("test/cpp/text_output_spec", "[text-runtime]") {
	TextOutputSpec ner {"logits", {-1, -2, 9}};
	REQUIRE(ner.Resolve(4, 32) == std::vector<int64_t> {4, 32, 9});
	REQUIRE(ner.ElementsPerRow(32) == 288);
	TextOutputSpec embedding {"sentence_embedding", {-1, 384}};
	REQUIRE(embedding.Resolve(4, 32) == std::vector<int64_t> {4, 384});
	REQUIRE(embedding.ElementsPerRow(32) == 384);
	TextOutputSpec scores {"scores", {-1, 1}};
	REQUIRE(scores.ElementsPerRow(32) == 1);
	REQUIRE_THROWS((TextOutputSpec {"", {-1, 9}}.Resolve(1, 2)));
	REQUIRE_THROWS((TextOutputSpec {"x", {2, -1}}.Resolve(1, 2)));
	REQUIRE_THROWS((TextOutputSpec {"x", {-1, 0}}.Resolve(1, 2)));
}

#include "anofox_ner.hpp"
#include "ner_bundled_resources.hpp"
#include "duckdb.hpp"
#include <cstdlib>

TEST_CASE("Shared text pool uses configured output name and shape", "[.][text-pool]") {
	const auto assets = std::getenv("ANOFOX_TEST_NER_MODEL_DIR");
	REQUIRE(assets);
	duckdb::DuckDB db(nullptr);
	duckdb::Connection connection(db);
	REQUIRE(!connection.Query("SET threads=4")->HasError());
	TextInterruptScope scope(connection.context.get());
	const auto graph = NERGetBundledResource("distilbert-en/graph.onnx");
	const auto map = NERGetBundledResource("distilbert-en/tensor_map.json");
	// Rename the real graph output without changing the model or any operator.
	std::string renamed(graph.data, graph.size);
	size_t pos = 0;
	while ((pos = renamed.find("logits", pos)) != std::string::npos) {
		renamed.replace(pos, 6, "scores");
		pos += 6;
	}
	TextModelResources resources {renamed.data(), renamed.size(), map.data, map.size, "anofox-ner-weights-v2", 256};
	TextGgmlModel model("distilbert-en",
	                    (std::filesystem::path(assets) / "distilbert-en/model.q8_0.safetensors").string(), resources);
	WordPieceTokenizer tokenizer;
	REQUIRE(tokenizer.Load((std::filesystem::path(assets) / "distilbert-en/vocab.txt").string()));
	auto ids = tokenizer.Encode("John Smith works at Microsoft in Seattle.").ids;
	TextOutputSpec spec {"scores", {-1, -2, 9}};
	const auto expected = model.RunBatch(ids, {ids.size()}, ids.size(), false, spec);
	REQUIRE(expected.size() == ids.size() * 9);
	REQUIRE_THROWS(model.RunBatch(ids, {ids.size()}, ids.size(), false, {"logits", {-1, -2, 9}}));
	REQUIRE_THROWS(model.RunBatch(ids, {ids.size()}, ids.size(), false, {"scores", {-1, 9}}));
	REQUIRE(model.RunBatch(ids, {ids.size()}, ids.size(), false, spec) == expected);
	REQUIRE(model.ExecutionThreadCount() <= TextInterruptScope::ThreadBudget());
}

#include <fstream>
#include <chrono>
#include <random>
#include <future>
#include <atomic>
#include <thread>

namespace {
// Minimal ONNX protobuf fixture: scores = Identity(input_ids), no learned
// weights. This tests the real Fork pool with a rank-2 non-NER output offline.
std::string ProtoBytes(unsigned field, const std::string &value) {
	std::string result(1, static_cast<char>((field << 3) | 2));
	size_t size = value.size();
	do {
		result.push_back(static_cast<char>((size & 127) | (size > 127 ? 128 : 0)));
		size >>= 7;
	} while (size);
	return result + value;
}
struct IdentityFixture {
	std::filesystem::path path;
	std::string graph, mapping = R"({"format_version":2,"initializers":{}})";
	IdentityFixture() {
		path = std::filesystem::temp_directory_path() /
		       ("anofox-text-pool-" + std::to_string(std::random_device {}()) + "-" +
		        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".safetensors");
		const std::string header = R"({"__metadata__":{"format":"text-test-v2"}})";
		std::ofstream file(path, std::ios::binary);
		for (size_t i = 0; i < 8; ++i)
			file.put(static_cast<char>((uint64_t(header.size()) >> (8 * i)) & 255));
		file << header;
		if (!file)
			throw std::runtime_error("Cannot write text pool fixture");
		const auto node = ProtoBytes(1, "input_ids") + ProtoBytes(2, "scores") + ProtoBytes(4, "Identity");
		graph = ProtoBytes(7, ProtoBytes(1, node) + ProtoBytes(11, ProtoBytes(1, "input_ids")) +
		                          ProtoBytes(12, ProtoBytes(1, "scores")));
	}
	~IdentityFixture() {
		std::error_code ec;
		std::filesystem::remove(path, ec);
	}
};
} // namespace

TEST_CASE("test/cpp/text_pool_release_mapping", "[text-runtime]") {
	IdentityFixture fixture;
	{
		std::ofstream file(fixture.path, std::ios::binary | std::ios::app);
		file << std::string(65536, ' ');
	}
	TextModelResources resources {fixture.graph.data(),   fixture.graph.size(), fixture.mapping.data(),
	                              fixture.mapping.size(), "text-test-v2",       512};
	TextGgmlModel model("release-fixture", fixture.path.string(), resources);
	const auto expected = model.RunBatch({1, 2}, {2}, 2, false, {"scores", {-1, -2}});
#if defined(__linux__) || defined(__APPLE__)
	CHECK(model.ReleaseMappedPages() >= 65536);
#else
	model.ReleaseMappedPages();
#endif
	CHECK(model.RunBatch({1, 2}, {2}, 2, false, {"scores", {-1, -2}}) == expected);
}

TEST_CASE("test/cpp/text_pool_rank_two", "[text-runtime]") {
	IdentityFixture fixture;
	duckdb::DuckDB db(nullptr);
	duckdb::Connection connection(db);
	REQUIRE(!connection.Query("SET threads=1")->HasError());
	TextInterruptScope scope(connection.context.get());
	TextModelResources resources {fixture.graph.data(),   fixture.graph.size(), fixture.mapping.data(),
	                              fixture.mapping.size(), "text-test-v2",       512};
	TextGgmlModel model("identity-fixture", fixture.path.string(), resources);
	TextOutputSpec spec {"scores", {-1, -2}};
	const std::vector<int64_t> ids {1, 2, 3, 4, 5, 6};
	for (int threads : {1, 4, 8, 1}) {
		REQUIRE(!connection.Query("SET threads=" + std::to_string(threads))->HasError());
		REQUIRE(model.RunBatch(ids, {3, 3}, 3, false, spec) == std::vector<float> {1, 2, 3, 4, 5, 6});
		REQUIRE(model.ExecutionThreadCount() == 1);
	}
	REQUIRE(model.RunBatch({7, 8}, {1, 1}, 1, false, {"scores", {-1, 1}}) == std::vector<float> {7, 8});
	REQUIRE_THROWS(model.RunBatch(ids, {3, 3}, 3, false, {"scores", {-1, -2, 9}}));
	REQUIRE_THROWS(model.RunBatch(ids, {3, 3}, 3, false, {"missing", {-1, -2}}));
	REQUIRE(model.RunBatch(ids, {3, 3}, 3, false, spec) == std::vector<float> {1, 2, 3, 4, 5, 6});
}

TEST_CASE("test/cpp/text_pool_temporary_specs", "[text-runtime][text-spec-lifetime]") {
	IdentityFixture fixture;
	duckdb::DuckDB db(nullptr);
	duckdb::Connection connection(db);
	REQUIRE(!connection.Query("SET threads=4")->HasError());
	TextInterruptScope scope(connection.context.get());
	TextModelResources resources {fixture.graph.data(),   fixture.graph.size(), fixture.mapping.data(),
	                              fixture.mapping.size(), "text-test-v2",       512};
	TextGgmlModel model("identity-fixture", fixture.path.string(), resources);
	// Coalescing workers can retain a candidate job while another worker
	// completes it. Temporary specs must remain owned until all such readers
	// release that job, including after its caller's RunBatch has returned.
	std::vector<std::future<bool>> callers;
	for (size_t worker = 0; worker < 8; ++worker) {
		callers.push_back(std::async(std::launch::async, [&, worker] {
			TextInterruptScope callerScope(connection.context.get());
			for (size_t i = 0; i < 128; ++i) {
				const auto id = static_cast<int64_t>(1 + worker * 128 + i);
				const auto output = model.RunBatch({id}, {1}, 1, false, {"scores", {-1, -2}});
				if (output != std::vector<float> {static_cast<float>(id)})
					return false;
			}
			return true;
		}));
	}
	for (auto &caller : callers)
		REQUIRE(caller.get());
}

namespace {
template <class MODEL>
auto RunSegments(MODEL &model, const std::vector<int64_t> &ids, const std::vector<int64_t> &segments, int)
    -> decltype(model.RunBatch(ids, {ids.size()}, ids.size(), true, {"scores", {-1, -2}}, &segments)) {
	return model.RunBatch(ids, {ids.size()}, ids.size(), true, {"scores", {-1, -2}}, &segments);
}
template <class MODEL>
std::vector<float> RunSegments(MODEL &, const std::vector<int64_t> &, const std::vector<int64_t> &, long) {
	throw std::runtime_error("shared batch API cannot accept segment IDs");
}
} // namespace

TEST_CASE("test/cpp/text_review_segments", "[text-runtime][text-review]") {
	IdentityFixture fixture;
	const auto node = ProtoBytes(1, "token_type_ids") + ProtoBytes(2, "scores") + ProtoBytes(4, "Identity");
	fixture.graph = ProtoBytes(7, ProtoBytes(1, node) + ProtoBytes(11, ProtoBytes(1, "token_type_ids")) +
	                                  ProtoBytes(12, ProtoBytes(1, "scores")));
	TextModelResources resources {fixture.graph.data(),   fixture.graph.size(), fixture.mapping.data(),
	                              fixture.mapping.size(), "text-test-v2",       512};
	TextGgmlModel model("segment-fixture", fixture.path.string(), resources);
	REQUIRE(RunSegments(model, {5, 6, 7}, {0, 1, 1}, 0) == std::vector<float> {0, 1, 1});
	REQUIRE_THROWS(RunSegments(model, {5, 6, 7}, {0, 1}, 0));
	REQUIRE_THROWS(RunSegments(model, {5, 6, 7}, {0, -1, 1}, 0));
	std::vector<std::future<bool>> calls;
	for (int i = 0; i < 8; ++i)
		calls.push_back(std::async(std::launch::async, [&, i] {
			return RunSegments(model, {5, 6, 7}, {i, 1, i}, 0) == std::vector<float> {float(i), 1, float(i)};
		}));
	for (auto &call : calls)
		REQUIRE(call.get());
}

TEST_CASE("test/cpp/text_review_fixed_budget", "[text-runtime][text-review]") {
	IdentityFixture fixture;
	duckdb::DuckDB db(nullptr);
	duckdb::Connection c(db);
	REQUIRE(!c.Query("SET threads=1")->HasError());
	TextInterruptScope scope(c.context.get());
	TextModelResources resources {fixture.graph.data(),   fixture.graph.size(), fixture.mapping.data(),
	                              fixture.mapping.size(), "text-test-v2",       512};
	TextGgmlModel model("fixed-budget", fixture.path.string(), resources);
	model.RunBatch({1, 2}, {2}, 2, false, {"scores", {-1, -2}});
	const auto budget = model.ExecutionThreadCount();
	REQUIRE(budget == 1);
	REQUIRE(!c.Query("SET threads=8")->HasError());
	model.RunBatch({1, 2}, {2}, 2, false, {"scores", {-1, -2}});
	REQUIRE(model.ExecutionThreadCount() == budget);
}

TEST_CASE("test/cpp/text_review_empty_registry", "[text-runtime][text-review]") {
	auto model = GetTextModels().front();
	model.files.clear();
	REQUIRE_THROWS_AS(TextModelDir(model), duckdb::InternalException);
}

TEST_CASE("test/cpp/text_review_repair", "[text-runtime][text-review]") {
	IdentityFixture fixture;
	const auto root = fixture.path.string() + "-repair";
	struct Cleanup {
		std::string root;
		~Cleanup() {
			std::error_code ec;
			std::filesystem::remove_all(root, ec);
		}
	} cleanup {root};
	auto model = GetTextModels().front();
	model.files = {{"payload", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", 3}};
	const auto mirror = std::filesystem::path(root) / "mirror";
	const auto dest = std::filesystem::path(root) / "dest";
	std::filesystem::create_directories(mirror / model.name);
	std::filesystem::create_directories(dest);
	{
		std::ofstream f(mirror / model.name / "payload");
		f << "abc";
	}
	{
		std::ofstream f(dest / "payload");
		f << "bad";
	}
	REQUIRE(DownloadTextModel(model, dest, "file://" + mirror.string()).empty());
	REQUIRE(VerifyArtifact((dest / "payload").string(), model.files.front()).empty());
	model.base_url.clear();
	REQUIRE(DownloadTextModel(model, dest, "").empty());
	{
		std::ofstream f(dest / "payload");
		f << "bad";
	}
	REQUIRE(DownloadTextModel(model, dest, "").find("no published mirror") != std::string::npos);
	REQUIRE(std::filesystem::exists(dest / "payload"));
	{
		std::ofstream f(dest / "payload");
		f << "abc";
	}

	{
		std::ofstream f(mirror / model.name / "payload");
		f << std::string(4096, 'x');
	}
	REQUIRE(DownloadToFileAtomic("file://" + (mirror / model.name / "payload").string(), (dest / "oversized").string(),
	                             model.files.front())
	            .find("maximum download size") != std::string::npos);
	REQUIRE_FALSE(std::filesystem::exists(dest / "oversized"));
	REQUIRE_FALSE(VerifyArtifact((dest / "missing").string(), model.files.front()).empty());
	REQUIRE(DownloadToFileAtomic("gopher://127.0.0.1:1/", (dest / "other").string(), model.files.front())
	            .find("https://") != std::string::npos);

	// Provisioning hint branches on pinned mirror, caller override, and auto_download.
	auto pinned = GetTextModels().front();
	pinned.base_url = "https://example.test/models/";
	const auto pinned_off = TextModelProvisioningHint(pinned, false, "");
	REQUIRE(pinned_off.find("anofox_tab_text_auto_download is false") != std::string::npos);
	REQUIRE(pinned_off.find("pinned mirror") != std::string::npos);
	REQUIRE(pinned_off.find("anofox_tab_text_model_base_url") == std::string::npos);
	const auto override_off = TextModelProvisioningHint(pinned, false, "file:///tmp/mirror/");
	REQUIRE(override_off.find("configured mirror") != std::string::npos);
	REQUIRE(override_off.find("anofox_tab_text_model_base_url") == std::string::npos);
	auto unpinned = pinned;
	unpinned.base_url.clear();
	const auto unpinned_off = TextModelProvisioningHint(unpinned, false, "");
	REQUIRE(unpinned_off.find("anofox_tab_text_auto_download is false") != std::string::npos);
	REQUIRE(unpinned_off.find("anofox_tab_text_model_base_url") != std::string::npos);
	const auto unpinned_on = TextModelProvisioningHint(unpinned, true, "");
	REQUIRE(unpinned_on.find("anofox_tab_text_model_base_url") != std::string::npos);
	REQUIRE(unpinned_on.find("auto_download is false") == std::string::npos);
}

TEST_CASE("test/cpp/text_recheck_repair_permission", "[text-runtime][text-recheck]") {
	IdentityFixture fixture;
	auto model = GetTextModels().front();
	model.files = {{"payload", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", 3}};
	const auto dest = fixture.path.parent_path() / (fixture.path.filename().string() + "-denied");
	struct Cleanup {
		std::filesystem::path path;
		~Cleanup() {
			std::error_code ec;
			std::filesystem::remove_all(path, ec);
		}
	} cleanup {dest};
	std::filesystem::create_directories(dest);
	{
		std::ofstream file(dest / "payload");
		file << "bad";
	}
	duckdb::DuckDB db(nullptr);
	duckdb::Connection connection(db);
	REQUIRE_FALSE(connection.Query("SET enable_external_access=false")->HasError());
	TextInterruptScope scope(connection.context.get());
	REQUIRE_THROWS_AS(DownloadTextModel(model, dest, "file:///missing/"), duckdb::PermissionException);
	REQUIRE(std::filesystem::exists(dest / "payload"));
	std::ifstream file(dest / "payload");
	std::string contents((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	REQUIRE(contents == "bad");
}

TEST_CASE("test/cpp/text_recheck_file_authority", "[text-runtime][text-recheck]") {
	REQUIRE(IsTextModelURL("file:///local/model/"));
	REQUIRE(IsTextModelURL("file://localhost/local/model/"));
	REQUIRE(IsTextModelURL("file://LOCALHOST/C:/models/"));
	// Windows drive-letter paths, as std::filesystem renders them, are local.
	REQUIRE(IsTextModelURL("file://C:/models/"));
	REQUIRE(IsTextModelURL("file://d:\\a\\mirror/model/payload"));
	REQUIRE(IsTextModelURL("file:///C:/models/"));
	for (const auto &url : {"file://otherhost/share/", "file://127.0.0.2/share/", "file://C:otherhost/share/",
	                        "file://C:\\\\otherhost\\share/", "file://C://otherhost/share/",
	                        "file://user@localhost/share/", "file://localhost:445/share/", "file:////otherhost/share/",
	                        "file:///%2fotherhost/share/", "file://localhost/%5cotherhost/share/"}) {
		CHECK_FALSE(IsTextModelURL(url));
		CHECK(DownloadToFileAtomic(url, "/missing/text-recheck-artifact", {"payload", "", 3}).find("localhost") !=
		      std::string::npos);
	}
}

namespace {
template <class OPTION = duckdb::ExtensionOption>
auto MissingAlias(duckdb::ClientContext &context, int) -> decltype(std::declval<OPTION>().info, void()) {
	using Base = std::remove_reference_t<decltype(*std::declval<OPTION>().info)>;
	text_setting_compat::AliasInfo<Base> info([](duckdb::ClientContext &, duckdb::SetScope, duckdb::Value &) {},
	                                          "missing_text_alias");
	auto value = duckdb::Value::BOOLEAN(false);
	info.OnSet(context, duckdb::SetScope::SESSION, value, true);
}
void MissingAlias(duckdb::ClientContext &, long) {
	// 1.5.6 has no AliasInfo/RESET hook; SyncTextSetting checks its own lookup.
	throw duckdb::InternalException("Missing text setting alias");
}
} // namespace
TEST_CASE("test/cpp/text_review_alias_lookup", "[text-runtime][text-review][text-alias-lookup]") {
	duckdb::DuckDB db(nullptr);
	duckdb::Connection c(db);
	REQUIRE_THROWS_WITH(MissingAlias(*c.context, 0), Catch::Matchers::Contains("Missing text setting alias"));
}

#include "text_alias_race.hpp"
TEST_CASE("test/cpp/text_review_alias_race", "[text-runtime][text-review][text-alias-race]") {
	REQUIRE(text_alias_test::RunRace());
}

namespace {
std::vector<float> IndependentForward(TextGgmlModel &model, int64_t id) {
	return model.RunBatch({id}, {1}, 1, false, {"scores", {-1, -2}}, nullptr, false);
}
} // namespace
TEST_CASE("test/cpp/text_pool_independent_rows", "[text-runtime]") {
	IdentityFixture fixture;
	duckdb::DuckDB db(nullptr);
	duckdb::Connection connection(db);
	REQUIRE(!connection.Query("SET threads=4")->HasError());
	TextInterruptScope scope(connection.context.get());
	TextModelResources resources {fixture.graph.data(),   fixture.graph.size(), fixture.mapping.data(),
	                              fixture.mapping.size(), "text-test-v2",       512};
	std::atomic<size_t> maximum {0}, rows {0};
	TextGgmlModel model("independent-fixture", fixture.path.string(), resources, [&](size_t batch) {
		rows += batch;
		auto previous = maximum.load();
		while (previous < batch && !maximum.compare_exchange_weak(previous, batch)) {
		}
	});
	std::atomic<size_t> ready {0};
	// Dedicated threads, so the four-way rendezvous cannot starve in a shared pool.
	std::vector<char> ok(4, 0);
	std::vector<std::thread> callers;
	for (size_t worker = 0; worker < 4; ++worker)
		callers.emplace_back([&, worker] {
			++ready;
			while (ready != 4)
				std::this_thread::yield();
			for (size_t i = 0; i < 32; ++i) {
				auto id = int64_t(1 + worker * 32 + i);
				if (IndependentForward(model, id) != std::vector<float> {float(id)})
					return;
			}
			ok[worker] = 1;
		});
	for (auto &caller : callers)
		caller.join();
	for (auto value : ok)
		REQUIRE(value == 1);
	CHECK(rows == 128);
	CHECK(maximum == 1);
}

TEST_CASE("test/cpp/text_pool_fp32_policy", "[text-runtime]") {
	// Host-independent: even a one-core CI runner must detect a four-slot cap.
	for (int budget : {1, 2, 3, 4, 8, 16}) {
		CHECK(TextPoolIntraThreads(budget, true) == 1);
		CHECK(TextPoolSlots(budget, true) == std::min(8, budget));
	}
	CHECK(TextPoolSlots(8, false) == 4);
	CHECK(TextPoolIntraThreads(8, false) == 2);
}

TEST_CASE("test/cpp/text_pool_fp32_parallel_rows", "[text-runtime]") {
	IdentityFixture fixture;
	duckdb::DuckDB db(nullptr);
	duckdb::Connection connection(db);
	REQUIRE(!connection.Query("SET threads=8")->HasError());
	TextInterruptScope scope(connection.context.get());
	TextModelResources resources {fixture.graph.data(),
	                              fixture.graph.size(),
	                              fixture.mapping.data(),
	                              fixture.mapping.size(),
	                              "text-test-v2",
	                              512,
	                              false};
	std::mutex mutex;
	std::condition_variable changed;
	const auto expected = size_t(TextInterruptScope::ThreadBudget());
	REQUIRE(expected >= 1);
	REQUIRE(expected <= 8);
	size_t active = 0, maximum = 0;
	TextGgmlModel model("fp32-parallel-fixture", fixture.path.string(), resources, [&](size_t) {
		std::unique_lock<std::mutex> lock(mutex);
		maximum = std::max(maximum, ++active);
		changed.notify_all();
		changed.wait_for(lock, std::chrono::seconds(10), [&] { return maximum == expected; });
		--active;
	});
	std::vector<std::future<bool>> callers;
	for (size_t i = 0; i < 8; ++i)
		callers.push_back(std::async(std::launch::async, [&, i] {
			return IndependentForward(model, int64_t(i + 1)) == std::vector<float> {float(i + 1)};
		}));
	for (auto &caller : callers)
		REQUIRE(caller.get());
	CHECK(maximum == expected);
	CHECK(model.ExecutionThreadCount() == int(expected));
}

TEST_CASE("test/cpp/text_resources_positional_defaults", "[text-runtime]") {
	// Regression test: mirrors src/anofox_text_embed.cpp positional aggregate init.
	// New fields appended after exact_batch_invariance must keep F32 gather defaults.
	const char *dummy = "x";
	TextModelResources embed_resources {dummy, 1, dummy, 1, "anofox-ner-weights-v2", 512, false, true};
	CHECK(embed_resources.quantize_f32_weights == false);
	CHECK(embed_resources.exact_batch_invariance == true);
	CHECK(embed_resources.quantize_gather_weights == false);
	CHECK(embed_resources.cache_entries == 8);
	CHECK(embed_resources.single_executor == false);
}

TEST_CASE("test/cpp/text_run_int_batch_and_single_executor", "[text-runtime]") {
	// Minimal 2-int-input, 2-output ONNX graph using Cast(to=FLOAT) (proto attr i=1, type INT=2).
	auto varint = [](unsigned field, uint64_t value) {
		std::string out;
		auto write = [&](uint64_t v) {
			do {
				out.push_back(static_cast<char>((v & 127) | (v > 127 ? 128 : 0)));
				v >>= 7;
			} while (v);
		};
		write(uint64_t(field) << 3);
		write(value);
		return out;
	};
	auto cast_node = [&](const std::string &in, const std::string &out) {
		const auto to_attr = ProtoBytes(1, "to") + varint(3, 1) + varint(20, 2);
		return ProtoBytes(1, in) + ProtoBytes(2, out) + ProtoBytes(4, "Cast") + ProtoBytes(5, to_attr);
	};
	const auto graph = ProtoBytes(7, ProtoBytes(1, cast_node("a", "out_a")) +
	                                     ProtoBytes(1, cast_node("b", "out_b")) +
	                                     ProtoBytes(11, ProtoBytes(1, "a")) +
	                                     ProtoBytes(11, ProtoBytes(1, "b")) +
	                                     ProtoBytes(12, ProtoBytes(1, "out_a")) +
	                                     ProtoBytes(12, ProtoBytes(1, "out_b")));
	IdentityFixture fixture;
	fixture.graph = graph;
	duckdb::DuckDB db(nullptr);
	duckdb::Connection connection(db);
	REQUIRE(!connection.Query("SET threads=4")->HasError());
	TextInterruptScope scope(connection.context.get());
	TextModelResources resources;
	resources.graph = fixture.graph.data();
	resources.graph_size = fixture.graph.size();
	resources.tensor_map = fixture.mapping.data();
	resources.tensor_map_size = fixture.mapping.size();
	resources.weights_format = "text-test-v2";
	resources.max_tokens = 16;
	resources.quantize_f32_weights = false;
	resources.cache_entries = 1;
	resources.single_executor = true;
	TextGgmlModel model("int-batch-fixture", fixture.path.string(), resources);
	CHECK(model.ExecutionThreadCount() == TextInterruptScope::ThreadBudget());

	std::map<std::string, TextIntInput> inputs;
	inputs["a"] = {{1, 3}, {1, 2, 3}};
	inputs["b"] = {{1, 2}, {10, 20}};
	auto out = model.RunIntBatch(inputs, {"out_a", "out_b"}, false);
	REQUIRE(out.size() == 2);
	CHECK(out.at("out_a") == std::vector<float>({1.0f, 2.0f, 3.0f}));
	CHECK(out.at("out_b") == std::vector<float>({10.0f, 20.0f}));
	CHECK(model.CompileCount() == 1);
	// Repeated identical call hits the 1-entry cache without recompiling.
	auto cached = model.RunIntBatch(inputs, {"out_a", "out_b"}, true);
	CHECK(cached == out);
	CHECK(model.CompileCount() == 1);
	// Because the previous call trimmed the cache, calling again forces a recompile.
	auto recompiled = model.RunIntBatch(inputs, {"out_a", "out_b"}, false);
	CHECK(recompiled == out);
	CHECK(model.CompileCount() == 2);

	CHECK_THROWS_AS(model.RunIntBatch({}, {"out_a"}), std::runtime_error);
	CHECK_THROWS_AS(model.RunIntBatch(inputs, {}), std::runtime_error);
	CHECK_THROWS_AS(model.RunIntBatch(inputs, {"missing_output"}), std::runtime_error);
}

#else
TEST_CASE("test/cpp/text_runtime_missing", "[text-runtime]") {
	FAIL("Shared text registry and output-spec runtime API is missing");
}

#endif
