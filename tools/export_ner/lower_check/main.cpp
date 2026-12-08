// Standalone artifact verification. No extension or adapter source changes.
#include "anofox_ggml_adapter/ggml_engine.hpp"
#include "anofox_ggml_adapter/ggml_lower.hpp"
#include <nlohmann/json.hpp>
#include <sys/mman.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <numeric>
#include <stdexcept>

using Json = nlohmann::json;
using namespace anofox::ggml_adapter;

class MappedWeights {
public:
    explicit MappedWeights(const std::string &path) {
        int fd = open(path.c_str(), O_RDONLY);
        if (fd < 0) throw std::runtime_error("Cannot open " + path);
        struct stat st {};
        if (fstat(fd, &st) || st.st_size < 8) { close(fd); throw std::runtime_error("Invalid safetensors length"); }
        _size = static_cast<size_t>(st.st_size);
        void *mapped = mmap(nullptr, _size, PROT_READ, MAP_PRIVATE, fd, 0);
        close(fd);
        if (mapped == MAP_FAILED) throw std::runtime_error("mmap failed");
        _data = static_cast<const uint8_t *>(mapped);
        try {
            uint64_t headerSize = 0;
            for (int i = 0; i < 8; ++i) headerSize |= uint64_t(_data[i]) << (8 * i);
            if (headerSize > _size - 8 || headerSize > 100 * 1024 * 1024) throw std::runtime_error("Invalid safetensors header");
            _offset = 8 + headerSize;
            _header = Json::parse(_data + 8, _data + _offset);
            if (_header.at("__metadata__").at("format") != "anofox-ner-weights-v2")
                throw std::runtime_error("Unsupported safetensors format");
        } catch (...) { munmap(const_cast<uint8_t *>(_data), _size); throw; }
    }
    ~MappedWeights() { munmap(const_cast<uint8_t *>(_data), _size); }
    MappedWeights(const MappedWeights &) = delete;
    MappedWeights &operator=(const MappedWeights &) = delete;

    ExternalWeight Lookup(const std::string &name, const std::vector<int64_t> &dims, const Json &mapping) const {
        const auto &entry = mapping.at("initializers").at(name);
        const auto key = entry.at("key").get<std::string>();
        const auto &tensor = _header.at(key);
        const auto meta = Json::parse(_header.at("__metadata__").at("tensor:" + key).get<std::string>());
        for (const auto *field : {"logical_shape", "ggml_type", "transposed"}) {
            if (entry.at(field) != meta.at(field)) throw std::runtime_error(name + ": metadata mismatch");
        }
        if (meta.at("logical_shape").get<std::vector<int64_t>>() != dims) throw std::runtime_error(name + ": shape mismatch");
        size_t count = 1;
        for (const auto dim : dims) {
            if (dim <= 0 || count > std::numeric_limits<size_t>::max() / static_cast<size_t>(dim))
                throw std::runtime_error(name + ": invalid dimensions");
            count *= dim;
        }
        const auto offsets = tensor.at("data_offsets").get<std::vector<size_t>>();
        if (offsets.size() != 2 || offsets[0] > offsets[1] || offsets[1] > _size - _offset)
            throw std::runtime_error(name + ": invalid byte range");
        const auto *bytes = _data + _offset + offsets[0];
        const size_t length = offsets[1] - offsets[0];
        ExternalWeight weight;
        weight.count = count;
        if (meta.at("ggml_type") == "q6_K") {
            if (dims.size() != 2 || dims[1] % 256 || count / 256 > SIZE_MAX / 210 ||
                meta.at("transposed") != false || tensor.at("dtype") != "U8" || length != count / 256 * 210 ||
                tensor.at("shape").get<std::vector<size_t>>() != std::vector<size_t>{length})
                throw std::runtime_error(name + ": invalid q6_K tensor");
            weight.weight_type = WeightType::Q6_K;
            weight.bytes = bytes;
            weight.byte_size = length;
            weight.transposed = false;
        } else if (meta.at("ggml_type") == "q8_0") {
            if (dims.size() != 2 || count % 32 || tensor.at("dtype") != "U8" || length != count / 32 * 34 ||
                tensor.at("shape").get<std::vector<size_t>>() != std::vector<size_t>{length})
                throw std::runtime_error(name + ": invalid q8_0 tensor");
            weight.weight_type = WeightType::Q8_0;
            weight.bytes = bytes;
            weight.byte_size = length;
            weight.transposed = meta.at("transposed").get<bool>();
        } else {
            if (meta.at("ggml_type") != "f32" || tensor.at("dtype") != "F32" || count > SIZE_MAX / 4 ||
                length != count * 4 || reinterpret_cast<uintptr_t>(bytes) % alignof(float) ||
                tensor.at("shape").get<std::vector<int64_t>>() != dims || meta.at("transposed") != false)
                throw std::runtime_error(name + ": invalid float tensor");
            weight.data = reinterpret_cast<const float *>(bytes);
        }
        return weight;
    }
private:
    const uint8_t *_data = nullptr;
    size_t _size = 0, _offset = 0;
    Json _header;
};

Json ReadJson(const std::string &path) {
    std::ifstream f(path);
    if (!f) throw std::runtime_error("Cannot read " + path);
    return Json::parse(f);
}

int main(int argc, char **argv) {
    if (argc != 4) {
        std::cerr << "Usage: ner_lower_check MODEL_DIR lower_inputs.json result.json\n";
        return 2;
    }
    Json result = {{"status", "error"}, {"records", Json::array()}};
    try {
        const uint16_t endian = 1;
        if (*reinterpret_cast<const uint8_t *>(&endian) != 1) throw std::runtime_error("Little-endian platform required");
        const std::string dir = argv[1];
        auto graph = anofox::onnxread::ParseModelFile(dir + "/graph.onnx");
        const auto mapping = ReadJson(dir + "/tensor_map.json");
        if (mapping.at("format_version") != 2 || mapping.at("initializers").size() != graph.initializers.size())
            throw std::runtime_error("Invalid tensor map format/count");
        MappedWeights weights(dir + "/model.q8_0.safetensors");
        std::vector<std::string> ops;
        for (const auto &node : graph.nodes) ops.push_back(node.op_type);
        const auto refusal = GgmlRefusal(ops);
        if (!refusal.empty()) throw std::runtime_error(refusal);
        GgmlExecutorConfig config;
        config.threads = 1;
        config.weight_type = WeightType::Q8_0;
        // Packed Q6_K tags override this setting. Preserve f32 position/type tables.
        config.gather_weight_type = WeightType::F32;
        result["weight_type"] = "Q8_0";
        result["gather_weight_type"] = "F32";
        result["injected_formats"] = Json::object();
        for (const auto &entry : mapping.at("initializers")) {
            const auto type = entry.at("ggml_type").get<std::string>();
            result["injected_formats"][type] = result["injected_formats"].value(type, 0) + 1;
        }
        config.weights = [&](const std::string &name, const std::vector<int64_t> &dims) {
            return weights.Lookup(name, dims, mapping);
        };
        GgmlExecutor executor(graph, config);
        try {
            executor.PreloadWeights();
            const auto cases = ReadJson(argv[2]);
            double maxDiff = 0;
            size_t matching = 0, tokenCount = 0;
            for (const auto &record : cases.at("records")) {
                GgmlRunOptions options;
                for (auto it = record.at("inputs").begin(); it != record.at("inputs").end(); ++it) {
                    const auto rows = it.value().get<std::vector<std::vector<int64_t>>>();
                    if (rows.empty() || rows[0].empty()) throw std::runtime_error("Empty input");
                    IntInput input;
                    input.shape = {static_cast<int64_t>(rows.size()), static_cast<int64_t>(rows[0].size())};
                    for (const auto &row : rows) {
                        if (row.size() != rows[0].size()) throw std::runtime_error("Ragged input");
                        input.values.insert(input.values.end(), row.begin(), row.end());
                    }
                    options.int_inputs[it.key()] = std::move(input);
                }
                const auto outputs = executor.Run({}, options);
                const auto &logits = outputs.at("logits");
                for (float v : logits.data) if (!std::isfinite(v)) throw std::runtime_error("Nonfinite ggml logits");
                const auto reference = record.at("quantized_logits").get<std::vector<std::vector<std::vector<float>>>>();
                if (reference.size() != 1 || logits.shape.size() != 3 || logits.shape[0] != 1 ||
                    static_cast<size_t>(logits.shape[1]) != reference[0].size())
                    throw std::runtime_error("Reference shape mismatch");
                const size_t labels = static_cast<size_t>(logits.shape[2]);
                const auto special = record.at("special_tokens_mask").get<std::vector<int>>();
                if (special.size() != reference[0].size()) throw std::runtime_error("Special mask size mismatch");
                for (size_t t = 0; t < reference[0].size(); ++t) {
                    const auto &ref = reference[0][t];
                    if (ref.size() != labels) throw std::runtime_error("Label dimension mismatch");
                    const auto begin = logits.data.begin() + t * labels;
                    for (size_t j = 0; j < labels; ++j) {
                        if (!std::isfinite(ref[j])) throw std::runtime_error("Nonfinite reference");
                        maxDiff = std::max(maxDiff, std::abs(double(begin[j]) - ref[j]));
                    }
                    if (!special[t]) {
                        ++tokenCount;
                        matching += std::max_element(begin, begin + labels) - begin ==
                                    std::max_element(ref.begin(), ref.end()) - ref.begin();
                    }
                }
                result["max_abs_logit_diff_vs_dequantized_ort"] = maxDiff;
                result["matching_tokens"] = matching;
                result["tokens"] = tokenCount;
                result["label_agreement_vs_dequantized_ort"] = tokenCount ? double(matching) / tokenCount : 1.0;
                result["records"].push_back({{"id", record.at("id")}, {"shape", logits.shape}, {"logits", logits.data}});
                std::cerr << "Ran " << record.at("id") << '\n';
            }
            result["status"] = "ok";
        } catch (const std::exception &e) {
            result["status"] = "refused";
            result["error"] = e.what();
            std::cerr << e.what() << '\n';
        }
        result["resident_weight_bytes"] = executor.ResidentWeightBytes();
        result["activation_bytes"] = executor.ActivationBytes();
        result["completed_sentences"] = result["records"].size();
    } catch (const std::exception &e) {
        result["error"] = e.what();
        std::cerr << e.what() << '\n';
    }
    std::ofstream output(argv[3]);
    output << result.dump(2) << '\n';
    if (!output) return 2;
    return result.at("status") == "ok" ? 0 : 1;
}
