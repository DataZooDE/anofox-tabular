#include "catch.hpp"
#include "anofox_tokenizer_unigram.hpp"
#include "test_fixture_env.hpp"
#include "yyjson.hpp"
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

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
    struct Fixture {
        const char *asset;
        const char *golden;
        size_t cases;
    };
    // gen_unigram.py: 5,027 real inputs / 35 synthetic inputs, each single/pair
    // at three truncation limits. Keep these cases stable when adding regressions.
    const Fixture fixtures[] = {
        {"model-0.json", "golden-0.jsonl", 30162},
        {"model-1.json", "golden-1.jsonl", 30162},
        {"model-2.json", "golden-2.jsonl", 30162},
        {"model-3.json", "golden-3.jsonl", 30162},
        {"synthetic-0.json", "synthetic-golden-0.jsonl", 210},
        {"synthetic-1.json", "synthetic-golden-1.jsonl", 210},
        {"synthetic-2.json", "synthetic-golden-2.jsonl", 210},
        {"synthetic-3.json", "synthetic-golden-3.jsonl", 210},
    };
    for (const auto &fixture : fixtures) {
        const auto dir = FixtureRoot();
        const auto path = dir + "/" + fixture.asset;
        std::ifstream goldens(dir + "/" + fixture.golden);
        const auto label = std::string("Unigram model ") + fixture.asset;
        if (!anofox_test::RequireFixtureAvailable(
                std::filesystem::exists(path) && goldens.good(), "ANOFOX_UNIGRAM_FIXTURES", label.c_str(),
                "run uv run tools/tokenizer_goldens/gen_unigram.py --corpus PATH")) {
            continue;
        }
        INFO("model " << fixture.asset);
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
        REQUIRE(count == fixture.cases);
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
        size_t i, count;
        yyjson_val *v;
        yyjson_arr_foreach(root, i, count, v) {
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
        out << R"({"normalizer":{"type":"Precompiled","precompiled_charsmap":"AAAAAA=="},"model":{"type":"Unigram","unk_id":0,"vocab":[["<unk>",0]]}})";
    }
    REQUIRE_FALSE(tokenizer.Load(path.string()));
}

namespace {
struct TokenizerAsset {
    std::filesystem::path path =
        std::filesystem::temp_directory_path() /
        ("unigram-hardening-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".json");
    ~TokenizerAsset() {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
    void Write(const std::string &json) {
        std::ofstream out(path);
        out << json;
    }
    bool Load(UnigramTokenizer &tokenizer, const std::string &json) {
        Write(json);
        return tokenizer.Load(path.string());
    }
};
const std::string SMALL_MODEL = R"("model":{"type":"Unigram","unk_id":0,"vocab":[["<unk>",0],["a",0],["b",0]]})";
std::string WrapModel(const std::string &fields) {
    return "{" + fields + "," + SMALL_MODEL + "}";
}
std::string NestedPipeline(const char *children, size_t depth) {
    std::string out;
    for (size_t i = 0; i < depth; ++i) {
        out += std::string("{\"type\":\"Sequence\",\"") + children + "\":[";
    }
    out += "null";
    for (size_t i = 0; i < depth; ++i) {
        out += "]}";
    }
    return out;
}
std::string TestCharsMap(const std::string &replacement, uint32_t leaf = 0, bool bad_transition = false) {
    std::vector<uint32_t> units(256, 0);
    units[97] = ((bad_transition ? 1024U : 96U) << 10) | 256 | 97;
    units[1] = 0x80000000U | leaf;
    std::string blob;
    auto append = [&](uint32_t n) {
        for (int i = 0; i < 4; ++i) {
            blob.push_back(char((n >> (8 * i)) & 255));
        }
    };
    append(uint32_t(units.size() * 4));
    for (auto u : units) {
        append(u);
    }
    blob += replacement;
    blob.push_back('\0');
    const char *alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string encoded;
    uint32_t acc = 0;
    int bits = 0;
    for (unsigned char c : blob) {
        acc = (acc << 8) | c;
        bits += 8;
        while (bits >= 6) {
            bits -= 6;
            encoded += alphabet[(acc >> bits) & 63];
        }
    }
    if (bits) {
        encoded += alphabet[(acc << (6 - bits)) & 63];
    }
    while (encoded.size() % 4) {
        encoded += '=';
    }
    return R"("normalizer":{"type":"Precompiled","precompiled_charsmap":")" + encoded + "\"}";
}
template <class T, class = void> struct HasBoundedEncode : std::false_type {};
template <class T>
struct HasBoundedEncode<T, std::void_t<decltype(std::declval<const T &>().Encode("a", size_t(0)))>> : std::true_type {};
template <class T> auto TruncateForTest(T &input, size_t n, int) -> decltype(input.Truncate(n), bool()) {
    input.Truncate(n);
    return true;
}
template <class T> bool TruncateForTest(T &, size_t, long) {
    return false;
}
template <class T>
auto MetadataForTest(const T &t, int) -> decltype(std::make_pair(t.MaxTokenId(), t.VocabularySize())) {
    return std::make_pair(t.MaxTokenId(), t.VocabularySize());
}
template <class T> std::pair<int64_t, size_t> MetadataForTest(const T &, long) {
    return {-1, 0};
}
} // namespace

TEST_CASE("test/cpp/unigram_pipeline_limits", "[unigram][unigram-hardening]") {
    TokenizerAsset asset;
    UnigramTokenizer tokenizer;
    for (auto normalizer : {true, false}) {
        const char *field = normalizer ? "normalizer" : "pre_tokenizer";
        const char *children = normalizer ? "normalizers" : "pretokenizers";
        CHECK_FALSE(asset.Load(tokenizer, WrapModel(std::string("\"") + field + "\":" + NestedPipeline(children, 16))));
        std::string nodes;
        for (size_t i = 0; i < 130; ++i) {
            nodes +=
                (i ? "," : "") + std::string(normalizer ? R"({"type":"Lowercase"})" : R"({"type":"WhitespaceSplit"})");
        }
        CHECK_FALSE(asset.Load(tokenizer, WrapModel(std::string("\"") + field + "\":{\"type\":\"Sequence\",\"" +
                                                    children + "\":[" + nodes + "]}")));
    }
}
TEST_CASE("test/cpp/unigram_deep_pipeline", "[unigram][unigram-deep]") {
    TokenizerAsset asset;
    UnigramTokenizer tokenizer;
    CHECK_FALSE(asset.Load(tokenizer, WrapModel("\"normalizer\":" + NestedPipeline("normalizers", 10000))));
    CHECK_FALSE(asset.Load(tokenizer, WrapModel("\"pre_tokenizer\":" + NestedPipeline("pretokenizers", 10000))));
}
TEST_CASE("test/cpp/unigram_growth_limits", "[unigram][unigram-hardening]") {
    TokenizerAsset asset;
    UnigramTokenizer tokenizer;
    std::string steps;
    for (int i = 0; i < 14; ++i) {
        steps += (i ? "," : "") + std::string(R"({"type":"Replace","pattern":{"String":"a"},"content":"aa"})");
    }
    REQUIRE(asset.Load(tokenizer, WrapModel("\"normalizer\":{\"type\":\"Sequence\",\"normalizers\":[" + steps + "]}")));
    CHECK_THROWS_WITH(tokenizer.Encode("a", 16), "unigram_tokenizer: normalization growth limit exceeded");
    REQUIRE(asset.Load(tokenizer, WrapModel(TestCharsMap(std::string(2048, 'a')))));
    CHECK_THROWS_WITH(tokenizer.Encode("a", 16), "unigram_tokenizer: normalization growth limit exceeded");
    REQUIRE(asset.Load(tokenizer, "{" + SMALL_MODEL + "}"));
    CHECK_THROWS_WITH(tokenizer.Encode(std::string(65537, 'a'), 16), "unigram_tokenizer: input byte limit exceeded");
    CHECK_THROWS_WITH(tokenizer.EncodePair(std::string(32769, 'a'), std::string(32768, 'b'), 16),
                      "unigram_tokenizer: input byte limit exceeded");
}
TEST_CASE("test/cpp/unigram_id_and_piece_limits", "[unigram][unigram-hardening]") {
    TokenizerAsset asset;
    UnigramTokenizer tokenizer;
    for (auto id : {"2147483648", "4611686018427387904"}) {
        CHECK_FALSE(
            asset.Load(tokenizer, WrapModel(std::string(R"("added_tokens":[{"id":)") + id + R"(,"content":"TAG"}])")));
        CHECK_FALSE(asset.Load(tokenizer, WrapModel(std::string(R"("padding":{"pad_id":)") + id + "}")));
        CHECK_FALSE(asset.Load(
            tokenizer,
            WrapModel(
                std::string(
                    R"("post_processor":{"type":"TemplateProcessing","single":[{"SpecialToken":{"id":"X","type_id":0}}],"pair":[],"special_tokens":{"X":{"ids":[)") +
                id + "]}}}")));
    }
    CHECK_FALSE(asset.Load(
        tokenizer,
        WrapModel(
            R"("post_processor":{"type":"TemplateProcessing","single":[],"pair":[],"special_tokens":{"unused":{"ids":[2147483648]}}})")));
    REQUIRE(asset.Load(tokenizer, WrapModel(R"("added_tokens":[{"id":60,"content":"TAG"}],"padding":{"pad_id":80})")));
    CHECK(MetadataForTest(tokenizer, 0) == std::make_pair(int64_t(80), size_t(3)));
    // Built outside the macro: MSVC mis-parses this raw string as a macro argument.
    const std::string long_piece_json =
        std::string("{\"model\":{\"type\":\"Unigram\",\"unk_id\":0,\"vocab\":[[\"<unk>\",0],[\"") +
        std::string(1025, 'a') + "\",0]]}}";
    CHECK_FALSE(asset.Load(tokenizer, long_piece_json));
}
TEST_CASE("test/cpp/unigram_unknown_candidate", "[unigram][unigram-hardening]") {
    TokenizerAsset asset;
    UnigramTokenizer tokenizer;
    REQUIRE(asset.Load(tokenizer, R"({"model":{"type":"Unigram","unk_id":null,"vocab":[["a",0],["ab",0]]}})"));
    REQUIRE(tokenizer.Encode("ab").ids == std::vector<int64_t>{1});
    CHECK_THROWS_WITH(tokenizer.Encode("z"), "unigram_tokenizer: unknown character encountered without unk_id");
}
TEST_CASE("test/cpp/unigram_word_boundaries", "[unigram][unigram-hardening]") {
    TokenizerAsset asset;
    UnigramTokenizer tokenizer;
    REQUIRE(asset.Load(
        tokenizer, WrapModel(R"("added_tokens":[{"id":9,"content":"TAG","single_word":true,"normalized":false}])")));
    for (auto s : {"TAG²", "TAG¼", "²TAG", "¼TAG"}) {
        auto ids = tokenizer.Encode(s).ids;
        CHECK(std::find(ids.begin(), ids.end(), 9) != ids.end());
    }
    for (auto s : {"TAGa", "TAGⅣ", "TAG\u0301", "TAG\u200d", "TAGⒶ", "TAG🄰", "TAG🅐", "TAG🅰"}) {
        auto ids = tokenizer.Encode(s).ids;
        CHECK(std::find(ids.begin(), ids.end(), 9) == ids.end());
    }
}
TEST_CASE("test/cpp/unigram_regex_subset", "[unigram][unigram-hardening]") {
    TokenizerAsset asset;
    UnigramTokenizer tokenizer;
    for (auto pattern :
         {R"(\\w+)", R"(\\W)", R"(\\s+)", R"(\\S)", R"(\\d)", R"(\\D)", R"(\\b)", R"(\\B)", "[[:alpha:]]"}) {
        CHECK_FALSE(
            asset.Load(tokenizer, WrapModel(std::string(R"("normalizer":{"type":"Replace","pattern":{"Regex":")") +
                                            pattern + R"("},"content":"x"})")));
    }
    REQUIRE(asset.Load(tokenizer,
                       WrapModel(R"("normalizer":{"type":"Replace","pattern":{"Regex":" {2,}"},"content":" "})")));
}
TEST_CASE("test/cpp/unigram_charsmap_validation", "[unigram][unigram-hardening]") {
    TokenizerAsset asset;
    UnigramTokenizer tokenizer;
    // All fixtures have the same valid model; only the trie/replacement differs.
    REQUIRE(asset.Load(tokenizer, WrapModel(TestCharsMap("b"))));
    CHECK(tokenizer.Encode("a").ids == std::vector<int64_t>{2});
    CHECK_FALSE(asset.Load(tokenizer, WrapModel(TestCharsMap("b", 0, true))));
    CHECK_FALSE(asset.Load(tokenizer, WrapModel(TestCharsMap("b", 100))));
    CHECK_FALSE(asset.Load(tokenizer, WrapModel(TestCharsMap("ab", 1))));
}
TEST_CASE("test/cpp/unigram_truncate_and_overloads", "[unigram][unigram-hardening]") {
    TokenizedInput input{{1, 2, 3}, {{0, 1}, {1, 2}, {2, 3}}, {0, 0, 1}};
    REQUIRE(TruncateForTest(input, 2, 0));
    CHECK(input.ids == std::vector<int64_t>{1, 2});
    CHECK(input.offsets == std::vector<std::pair<size_t, size_t>>{{0, 1}, {1, 2}});
    CHECK(input.type_ids == std::vector<int64_t>{0, 0});
    CHECK(HasBoundedEncode<WordPieceTokenizer>::value);
#if HAVE_SENTENCEPIECE
    CHECK(HasBoundedEncode<SentencePieceTokenizer>::value);
#endif
}
TEST_CASE("test/cpp/unigram_hidden_encode", "[unigram][unigram-hardening]") {
    CHECK(HasBoundedEncode<WordPieceTokenizer>::value);
}

TEST_CASE("test/cpp/unigram_concurrent_reload", "[unigram][unigram-hardening]") {
    TokenizerAsset first, second;
    first.Write("{" + SMALL_MODEL + "}");
    second.Write(R"({"model":{"type":"Unigram","unk_id":0,"vocab":[["<unk>",0],["b",0],["a",0]]}})");
    UnigramTokenizer tokenizer;
    REQUIRE(tokenizer.Load(first.path.string()));
    std::atomic<bool> start{false};
    std::atomic<size_t> failures{0};
    std::vector<std::thread> readers;
    for (int worker = 0; worker < 4; ++worker) {
        readers.emplace_back([&] {
            while (!start.load()) {
                std::this_thread::yield();
            }
            for (int i = 0; i < 1000; ++i) {
                try {
                    auto result = tokenizer.Encode(std::string(32, 'a'), 16);
                    if (result.ids.size() != 16 || result.offsets.size() != 16 || result.type_ids.size() != 16 ||
                        (result.ids[0] != 1 && result.ids[0] != 2) ||
                        !std::all_of(result.ids.begin(), result.ids.end(),
                                     [&](int64_t id) { return id == result.ids[0]; })) {
                        ++failures;
                    }
                } catch (...) {
                    ++failures;
                }
            }
        });
    }
    start = true;
    for (int i = 0; i < 30; ++i) {
        if (!tokenizer.Load((i % 2 ? first : second).path.string())) {
            ++failures;
        }
    }
    for (auto &reader : readers) {
        reader.join();
    }
    CHECK(failures == 0);
}

TEST_CASE("test/cpp/unigram_added_token_index", "[unigram][unigram-hardening]") {
    TokenizerAsset asset;
    UnigramTokenizer tokenizer;
    std::string added = R"("added_tokens":[)";
    for (int i = 0; i < 5000; ++i) {
        if (i) {
            added += ',';
        }
        added +=
            "{\"id\":" + std::to_string(i + 3) + ",\"content\":\"X" + std::to_string(i) + "\",\"normalized\":false}";
    }
    added += R"(,{"id":9000,"content":"X4999a","normalized":false},{"id":9001,"content":"x","normalized":true}])";
    REQUIRE(asset.Load(tokenizer, WrapModel(added + R"(,"normalizer":{"type":"Lowercase"})")));
    auto encoded = tokenizer.Encode("X4999aX4999AX");
    CHECK(encoded.ids == std::vector<int64_t>{9000, 5002, 1, 9001});
    CHECK(encoded.offsets == std::vector<std::pair<size_t, size_t>>{{0, 6}, {6, 11}, {11, 12}, {12, 13}});
}
