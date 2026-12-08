#include "catch.hpp"
#include "anofox_ner.hpp"
#include "anofox_ner_ggml.hpp"
#include "yyjson.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

namespace {
using namespace duckdb_yyjson;
using JsonDoc = std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)>;

JsonDoc ReadJson(const std::string &text) {
    JsonDoc doc(yyjson_read(text.data(), text.size(), 0), yyjson_doc_free);
    REQUIRE(doc);
    return doc;
}

std::string JsonString(yyjson_val *value) {
    REQUIRE(yyjson_is_str(value));
    return yyjson_get_str(value);
}
} // namespace

TEST_CASE("test/cpp/anofox_ner_fp32_public_span_cases", "[ner][goldens]") {
    const auto assets = std::getenv("ANOFOX_TEST_NER_MODEL_DIR");
    if (!assets) {
        WARN("Set ANOFOX_TEST_NER_MODEL_DIR to verify the seven public-span cases against fp32");
        return;
    }
    const auto root = std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
    size_t checked = 0;
    for (const std::string model : {"distilbert-en", "distilbert-multi", "bert-multi"}) {
        const auto directory = std::filesystem::path(assets) / model;
        std::ifstream configFile(directory / "config.json");
        REQUIRE(configFile.good());
        std::ostringstream configText;
        configText << configFile.rdbuf();
        const auto config = ReadJson(configText.str());
        const auto labels = yyjson_obj_get(yyjson_doc_get_root(config.get()), "id2label");
        REQUIRE(yyjson_is_obj(labels));
        const auto labelCount = yyjson_obj_size(labels);
        duckdb::anofox::WordPieceTokenizer tokenizer;
        REQUIRE(tokenizer.Load((directory / "vocab.txt").string()));
        duckdb::anofox::NERGgmlModel executor(model, (directory / "model.q8_0.safetensors").string());
        std::ifstream goldens(root / "test/data/ner_goldens" / (model + ".jsonl"));
        REQUIRE(goldens.good());
        std::string line;
        while (std::getline(goldens, line)) {
            const auto doc = ReadJson(line);
            auto row = yyjson_doc_get_root(doc.get());
            const auto id = JsonString(yyjson_obj_get(row, "id"));
            if (model == "distilbert-en" ? id != "en/29" :
                (id != "zh/27" && id != "zh/28" && id != "zh/29")) {
                continue;
            }
            CAPTURE(model, id);
            const auto input = tokenizer.Encode(JsonString(yyjson_obj_get(row, "text")));
            const auto reference = yyjson_obj_get(row, "reference");
            const auto tokenIds = yyjson_obj_get(reference, "token_ids");
            const auto expected = yyjson_obj_get(reference, "argmax_labels");
            REQUIRE(input.ids.size() == yyjson_arr_size(tokenIds));
            REQUIRE(input.ids.size() == yyjson_arr_size(expected));
            const auto logits = executor.Run(input.ids, model == "bert-multi", labelCount);
            for (size_t t = 0; t < input.ids.size(); ++t) {
                CAPTURE(t);
                REQUIRE(input.ids[t] == yyjson_get_sint(yyjson_arr_get(tokenIds, t)));
                const auto begin = logits.begin() + t * labelCount;
                const auto index = std::max_element(begin, begin + labelCount) - begin;
                const auto actual = JsonString(yyjson_obj_get(labels, std::to_string(index).c_str()));
                REQUIRE(actual == JsonString(yyjson_arr_get(expected, t)));
            }
            std::cout << "fp32 token parity: " << model << " " << id << ": " << input.ids.size()
                      << "/" << input.ids.size() << " labels match (including special tokens)\n";
            ++checked;
        }
    }
    REQUIRE(checked == 7);
}
