#include "catch.hpp"
#include "anofox_ner.hpp"
#include <filesystem>
#include <fstream>
#include <random>

TEST_CASE("test/cpp/anofox_ner_vocab_special_ids", "[ner][tokenizer]") {
    // Deliberately move every special token away from BERT's usual IDs.
    const auto path = std::filesystem::temp_directory_path() /
                      ("anofox-vocab-" + std::to_string(std::random_device{}()) + ".txt");
    struct Cleanup {
        std::filesystem::path path;
        ~Cleanup() { std::error_code ec; std::filesystem::remove(path, ec); }
    } cleanup{path};
    {
        std::ofstream out(path);
        out << "[UNK]\nAlice\n##son\n[SEP]\n[PAD]\n[CLS]\n!\nBerlin\n";
    }
    duckdb::anofox::WordPieceTokenizer tokenizer;
    REQUIRE(tokenizer.Load(path.string()));
    const auto tokens = tokenizer.Encode("Aliceson!");
    REQUIRE(tokens.ids == std::vector<int64_t>{5, 1, 2, 6, 3});
    REQUIRE(tokens.offsets[1] == std::make_pair(size_t(0), size_t(5)));
    REQUIRE(tokens.offsets[2] == std::make_pair(size_t(5), size_t(8)));
    REQUIRE(tokenizer.SequenceEndTokenId() == 3);
    REQUIRE(tokenizer.PaddingTokenId() == 4);
    // Preserve the existing splitter's per-character unknown-token behavior.
    REQUIRE(tokenizer.Encode("alice").ids == std::vector<int64_t>{5, 0, 0, 0, 0, 0, 3});
}
