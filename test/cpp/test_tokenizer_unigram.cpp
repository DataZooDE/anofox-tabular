#include "catch.hpp"
#include "anofox_tokenizer_unigram.hpp"
#include "yyjson.hpp"
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>

using namespace duckdb::anofox;
using namespace duckdb_yyjson;
namespace {
using Doc = std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)>;
Doc Parse(const std::string &s) {
    Doc doc(yyjson_read(s.data(), s.size(), 0), yyjson_doc_free);
    REQUIRE(doc);
    return doc;
}
std::string FixtureRoot() {
    const auto env = std::getenv("ANOFOX_UNIGRAM_FIXTURES");
    return env ? env : "test/data/tokenizer_unigram";
}
void Check(const TokenizedInput &actual, yyjson_val *root) {
    auto ids = yyjson_obj_get(root, "ids");
    auto types = yyjson_obj_get(root, "type_ids");
    auto offsets = yyjson_obj_get(root, "offsets");
    REQUIRE(actual.ids.size() == yyjson_arr_size(ids));
    REQUIRE(actual.type_ids.size() == actual.ids.size());
    REQUIRE(actual.offsets.size() == actual.ids.size());
    for (size_t i = 0; i < actual.ids.size(); ++i) {
        INFO("token " << i);
        REQUIRE(actual.ids[i] == yyjson_get_sint(yyjson_arr_get(ids, i)));
        REQUIRE(actual.type_ids[i] == yyjson_get_sint(yyjson_arr_get(types, i)));
        auto off = yyjson_arr_get(offsets, i);
        REQUIRE(actual.offsets[i].first == yyjson_get_uint(yyjson_arr_get(off, 0)));
        REQUIRE(actual.offsets[i].second == yyjson_get_uint(yyjson_arr_get(off, 1)));
    }
}
} // namespace

TEST_CASE("test/cpp/anofox_tokenizer_unigram_goldens", "[tokenizer][unigram]") {
    for (int model = 0; model < 8; ++model) {
        const auto dir = FixtureRoot();
        const auto suffix = std::to_string(model < 4 ? model : model - 4);
        const auto path = dir + (model < 4 ? "/model-" : "/synthetic-") + suffix + ".json";
        std::ifstream goldens(dir + (model < 4 ? "/golden-" : "/synthetic-golden-") + suffix + ".jsonl");
        if (!std::filesystem::exists(path) || !goldens) {
            WARN("SKIP Unigram model " << model
                                       << ": missing assets; run uv run tools/tokenizer_goldens/gen_unigram.py");
            continue;
        }
        INFO("model " << model);
        UnigramTokenizer tokenizer;
        REQUIRE(tokenizer.Load(path));
        REQUIRE(tokenizer.IsLoaded());
        std::string line;
        size_t count = 0;
        while (std::getline(goldens, line)) {
            auto doc = Parse(line);
            auto root = yyjson_doc_get_root(doc.get());
            auto a = yyjson_get_str(yyjson_obj_get(root, "a"));
            std::string input(a, yyjson_get_len(yyjson_obj_get(root, "a")));
            auto b = yyjson_obj_get(root, "b");
            auto limit = yyjson_get_uint(yyjson_obj_get(root, "max_length"));
            INFO("case " << count << ", limit " << limit << ", input " << input);
            auto actual = yyjson_is_null(b)
                              ? tokenizer.Encode(input, limit)
                              : tokenizer.EncodePair(input, std::string(yyjson_get_str(b), yyjson_get_len(b)), limit);
            Check(actual, root);
            ++count;
        }
        REQUIRE(count >= (model < 4 ? 5000 * 6 : 100));
    }
}

// Keep this outside test/*: the regular suite must not require benchmark assets.
TEST_CASE("bench/tokenizer/unigram", "[.][unigram-benchmark]") {
    for (int model = 0; model < 4; ++model) {
        UnigramTokenizer tokenizer;
        REQUIRE(tokenizer.Load(FixtureRoot() + "/model-" + std::to_string(model) + ".json"));
        std::ifstream file(FixtureRoot() + "/corpus.json");
        const std::string data((std::istreambuf_iterator<char>(file)), {});
        auto doc = Parse(data);
        auto root = yyjson_doc_get_root(doc.get());
        std::vector<std::string> corpus;
        for (size_t i = 0; i < yyjson_arr_size(root); ++i) {
            auto v = yyjson_arr_get(root, i);
            corpus.emplace_back(yyjson_get_str(v), yyjson_get_len(v));
        }
        for (auto &s : corpus) {
            tokenizer.Encode(s);
        }
        size_t tokens = 0;
        const auto start = std::chrono::steady_clock::now();
        for (int repeat = 0; repeat < 5; ++repeat) {
            for (auto &s : corpus) {
                tokens += tokenizer.Encode(s).ids.size();
            }
        }
        double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        std::cout << "unigram model=" << model << " tokens=" << tokens << " seconds=" << seconds
                  << " tokens/s=" << tokens / seconds << std::endl;
    }
}

TEST_CASE("test/cpp/anofox_tokenizer_unigram_contract", "[tokenizer][unigram]") {
    // Tiny, always-on HF 0.22.1 reference: no downloads or fixture skip.
    const std::string model = R"JSON({
      "normalizer":{"type":"Lowercase"},
      "pre_tokenizer":{"type":"Metaspace","replacement":"▁","prepend_scheme":"always","split":true},
      "post_processor":{"type":"TemplateProcessing",
        "single":[{"SpecialToken":{"id":"[CLS]","type_id":0}},{"Sequence":{"id":"A","type_id":0}},{"SpecialToken":{"id":"[SEP]","type_id":0}}],
        "pair":[{"SpecialToken":{"id":"[CLS]","type_id":0}},{"Sequence":{"id":"A","type_id":0}},{"SpecialToken":{"id":"[SEP]","type_id":0}},{"Sequence":{"id":"B","type_id":1}},{"SpecialToken":{"id":"[SEP]","type_id":1}}],
        "special_tokens":{"[CLS]":{"ids":[1]},"[SEP]":{"ids":[2]}}},
      "model":{"type":"Unigram","unk_id":0,"vocab":[["<unk>",0],["[CLS]",0],["[SEP]",0],["[PAD]",0],["▁",-2],["a",-3],["b",-3],["ab",-2]],"byte_fallback":false}
    })JSON";
    auto path =
        std::filesystem::temp_directory_path() /
        ("anofox-unigram-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".json");
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove(path, ec);
        }
    } cleanup{path};
    {
        std::ofstream out(path);
        out << model;
    }
    UnigramTokenizer tokenizer;
    REQUIRE_FALSE(tokenizer.IsLoaded());
    REQUIRE_THROWS_WITH(tokenizer.Encode("a"), "unigram_tokenizer: tokenizer is not loaded");
    REQUIRE(tokenizer.Load(path.string()));
    ITokenizer &base = tokenizer;
    const auto single = base.Encode("AB 🦊", 7);
    REQUIRE(single.ids == std::vector<int64_t>{1, 4, 7, 4, 0, 2});
    REQUIRE(single.offsets == std::vector<std::pair<size_t, size_t>>{{0, 0}, {0, 1}, {0, 2}, {2, 3}, {3, 7}, {0, 0}});
    const auto pair = base.EncodePair("a a a a a", "ab", 7);
    REQUIRE(pair.ids == std::vector<int64_t>{1, 4, 5, 2, 4, 7, 2});
    REQUIRE(pair.type_ids == std::vector<int64_t>{0, 0, 0, 0, 1, 1, 1});
    REQUIRE(base.EncodePair("", "").ids == std::vector<int64_t>{1, 2, 2});
    REQUIRE(tokenizer.SequenceEndTokenId() == 2);
    REQUIRE(tokenizer.PaddingTokenId() == 3);
    REQUIRE_THROWS_WITH(base.EncodePair("a", "b", 2),
                        "unigram_tokenizer: max_length is smaller than the template special-token count");
    REQUIRE_THROWS_WITH(tokenizer.Encode(std::string("\xff", 1)), "unigram_tokenizer: input is not valid UTF-8");
    // A failed reload must not leave the previous model silently active.
    {
        std::ofstream out(path);
        out << "{}";
    }
    REQUIRE_FALSE(tokenizer.Load(path.string()));
    REQUIRE_FALSE(tokenizer.IsLoaded());
    {
        std::ofstream out(path);
        out << R"({"normalizer":{"type":"Precompiled","precompiled_charsmap":"AAAAAA=="}})";
    }
    REQUIRE_FALSE(tokenizer.Load(path.string()));
}
