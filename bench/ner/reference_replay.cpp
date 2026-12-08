// Original fp32 benchmark replay. This executable links, rather than copies,
// production post-processing. Only the single-threaded benchmark can inject logits.
#include "anofox_ner.hpp"
#include "anofox_ner_ggml.hpp"
#include "anofox_pii.hpp"
#include "anofox_trace.hpp"

#include <nlohmann/json.hpp>
#include <cmath>
#include <fstream>
#include <iostream>

namespace duckdb {
namespace anofox {

class NERReferenceReplay {
public:
    NERReferenceReplay(const std::string &vocab, const std::string &configPath,
                       const std::string &modelName, const std::string &weights)
        : m_manager(NERModelManager::Instance()) {
        std::ifstream configStream(configPath);
        const auto config = nlohmann::json::parse(configStream);
        if (!m_tokenizer.Load(vocab)) {
            throw std::runtime_error("Cannot load reference vocabulary: " + vocab);
        }
        const auto &labels = config.at("id2label");
        for (size_t i = 0; i < labels.size(); ++i) {
            m_manager.labels_.push_back(labels.at(std::to_string(i)).get<std::string>());
        }
        m_tokenTypes = config.at("model_type").get<std::string>() == "bert";
        m_manager.auto_download_.store(false);
        m_manager.status_.store(NERStatus::LOADED);
        if (!weights.empty()) {
            m_model = std::make_unique<NERGgmlModel>(modelName, weights);
        }
        AnofoxTrace(AnofoxLogLevel::Debug, "ner: fp32 benchmark replay initialized");
    }

    nlohmann::json Process(const nlohmann::json &row) {
        using Json = nlohmann::json;
        const auto text = row.at("text").get<std::string>();
        const auto full = m_tokenizer.Encode(text);
        if (full.ids.size() < 2) {
            throw std::runtime_error("Reference tokenizer omitted special tokens");
        }
        const auto windows = PlanNERWindows(full.ids.size() - 2, NER_WINDOW_TOKENS - 2, NER_WINDOW_OVERLAP);
        const bool replay = row.contains("logits");
        const bool control = row.value("control", false);
        if ((replay && row.at("logits").size() != windows.size()) || (control && !m_model)) {
            throw std::runtime_error("Reference window count mismatch or control weights missing");
        }
        Json inputs = Json::array();
        std::vector<NEREntity> collected;
        for (size_t i = 0; i < windows.size(); ++i) {
            const auto part = windows.size() == 1 ? full : SliceTokenizedWindow(full, windows[i]);
            inputs.push_back({{"ids", part.ids}});
            if (!replay && !control) {
                continue;
            }
            const auto logits = control ? m_model->Run(part.ids, m_tokenTypes, m_manager.labels_.size())
                                        : row.at("logits").at(i).get<std::vector<float>>();
            if (logits.size() != part.ids.size() * m_manager.labels_.size() ||
                !std::all_of(logits.begin(), logits.end(), [](float x) { return std::isfinite(x); })) {
                throw std::runtime_error("Invalid reference logit shape or nonfinite value");
            }
            auto entities = m_manager.PostProcess(logits, part.ids.size(), text, part.offsets);
            const auto ownBegin = full.offsets[windows[i].own_begin + 1].first;
            const auto ownEnd = windows[i].own_end >= full.ids.size() - 2
                                    ? std::string::npos : full.offsets[windows[i].own_end + 1].first;
            for (auto &entity : entities) {
                if (windows.size() == 1 || (entity.start_pos >= ownBegin && entity.start_pos < ownEnd)) {
                    collected.push_back(std::move(entity));
                }
            }
        }
        Json output = {{"id", row.at("id")}, {"windows", inputs}};
        if (replay || control) {
            auto combined = windows.size() > 1 ? CombineWindowEntities(std::move(collected), text) : collected;
            // Every recognizer sees this row's NER result, including an empty
            // result. The ordinary NAME dictionary fallback remains active.
            m_manager.result_cache_->Put(text, combined);
            const auto matches = PIIEngine::Instance().Detect(
                text, {PIIType::NAME, PIIType::ORGANIZATION, PIIType::LOCATION, PIIType::MISC});
            auto predictions = Json::array();
            for (const auto &match : matches) {
                predictions.push_back({{"type", PIITypeToString(match.type)}, {"start_pos", match.start_pos},
                                       {"end_pos", match.end_pos}, {"confidence", match.confidence}});
            }
            output["predicted_bytes"] = predictions;
        }
        return output;
    }

private:
    NERModelManager &m_manager;
    WordPieceTokenizer m_tokenizer;
    std::unique_ptr<NERGgmlModel> m_model;
    bool m_tokenTypes = false;
};

} // namespace anofox
} // namespace duckdb

int main(int argc, char **argv) {
    try {
        if (argc != 3 && argc != 5) {
            throw std::runtime_error("Usage: anofox_ner_reference vocab.txt config.json [model weights]");
        }
        duckdb::anofox::AnofoxTraceConfig::Get().SetLevel(duckdb::anofox::AnofoxLogLevel::Warn);
        duckdb::anofox::NERReferenceReplay replay(argv[1], argv[2], argc == 5 ? argv[3] : "",
                                                 argc == 5 ? argv[4] : "");
        std::string line;
        while (std::getline(std::cin, line)) {
            std::cout << replay.Process(nlohmann::json::parse(line)).dump() << std::endl;
        }
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "NER reference replay: " << error.what() << std::endl;
        return 1;
    }
}
