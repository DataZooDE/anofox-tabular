// Mapping lifetime and platform handling adapted from DataZoo's anofox-decide
// src/decide_safetensors.cpp (itself adapted from anofox-tabfm). Packed tensor
// License: licenses/anofox-decide-MIT.txt.
// Packed tensor validation follows tools/export_ner/lower_check/main.cpp, format v2.
#include "anofox_ner_ggml.hpp"
#include "anofox_ner.hpp"
#include "anofox_ner_profile.hpp"
#include "anofox_trace.hpp"
#include "ner_bundled_resources.hpp"
#include "anofox_ggml_adapter/ggml_lower.hpp"
#include "anofox_ggml_adapter/devices.hpp"
#include "anofox_ggml_adapter/cpu_support.hpp"
#include "yyjson.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <limits>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace duckdb {
namespace anofox {
namespace {
using namespace duckdb_yyjson;
using namespace ::anofox::ggml_adapter;

struct DocFree {
    void operator()(yyjson_doc *doc) const { yyjson_doc_free(doc); }
};
using Doc = std::unique_ptr<yyjson_doc, DocFree>;
Doc Parse(const char *data, size_t size) {
    Doc doc(yyjson_read(data, size, 0));
    if (!doc || !yyjson_is_obj(yyjson_doc_get_root(doc.get()))) {
        throw std::runtime_error("NER artifact is not a JSON object");
    }
    return doc;
}
yyjson_val *Field(yyjson_val *object, const std::string &key) {
    auto val = yyjson_obj_get(object, key.c_str());
    if (!val) throw std::runtime_error("NER artifact missing field: " + key);
    return val;
}
std::string Text(yyjson_val *val) {
    if (!yyjson_is_str(val)) throw std::runtime_error("NER artifact expected string");
    return std::string(yyjson_get_str(val), yyjson_get_len(val));
}
bool Boolean(yyjson_val *val) {
    if (!yyjson_is_bool(val)) throw std::runtime_error("NER artifact expected boolean");
    return yyjson_get_bool(val);
}
std::vector<int64_t> Shape(yyjson_val *val) {
    if (!yyjson_is_arr(val)) throw std::runtime_error("NER artifact expected integer array");
    std::vector<int64_t> result;
    for (size_t i = 0; i < yyjson_arr_size(val); ++i) {
        auto item = yyjson_arr_get(val, i);
        if (!yyjson_is_int(item) || yyjson_get_sint(item) < 0) {
            throw std::runtime_error("NER artifact invalid dimension or offset");
        }
        result.push_back(yyjson_get_sint(item));
    }
    return result;
}

class MappedFile {
public:
    explicit MappedFile(const std::string &path) {
        // Construct handles before mapping; Reset also runs on partial failure.
        try {
#ifdef _WIN32
            const auto wide = std::filesystem::path(path).wstring();
            file_ = CreateFileW(wide.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file_ == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot open NER weights: " + path);
            LARGE_INTEGER length;
            if (!GetFileSizeEx(file_, &length) || length.QuadPart < 8) throw std::runtime_error("Invalid NER weights size");
            size_ = static_cast<size_t>(length.QuadPart);
            mapping_ = CreateFileMappingW(file_, nullptr, PAGE_READONLY, 0, 0, nullptr);
            if (!mapping_) throw std::runtime_error("Cannot map NER weights: " + path);
            data_ = static_cast<const uint8_t *>(MapViewOfFile(mapping_, FILE_MAP_READ, 0, 0, 0));
            if (!data_) throw std::runtime_error("Cannot map NER weights: " + path);
#else
            fd_ = open(path.c_str(), O_RDONLY);
            if (fd_ < 0) throw std::runtime_error("Cannot open NER weights: " + path);
            struct stat st {};
            if (fstat(fd_, &st) || st.st_size < 8) throw std::runtime_error("Invalid NER weights size");
            size_ = static_cast<size_t>(st.st_size);
            void *mapped = mmap(nullptr, size_, PROT_READ, MAP_PRIVATE, fd_, 0);
            if (mapped == MAP_FAILED) throw std::runtime_error("Cannot map NER weights: " + path);
            data_ = static_cast<const uint8_t *>(mapped);
#endif
        } catch (...) {
            Reset();
            throw;
        }
    }
    ~MappedFile() { Reset(); }
    MappedFile(const MappedFile &) = delete;
    MappedFile &operator=(const MappedFile &) = delete;
    const uint8_t *Data() const { return data_; }
    size_t Size() const { return size_; }
private:
    void Reset() {
#ifdef _WIN32
        if (data_) UnmapViewOfFile(data_);
        if (mapping_) CloseHandle(mapping_);
        if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
#else
        if (data_) munmap(const_cast<uint8_t *>(data_), size_);
        if (fd_ >= 0) close(fd_);
#endif
    }
    const uint8_t *data_ = nullptr;
    size_t size_ = 0;
#ifdef _WIN32
    HANDLE file_ = INVALID_HANDLE_VALUE;
    HANDLE mapping_ = nullptr;
#else
    int fd_ = -1;
#endif
};

} // namespace

struct NERGgmlModel::Impl {
    // Declaration order matters: executor dies before its graph and mapped buffers.
    MappedFile weights;
    Doc header;
    Doc mapping;
    size_t dataOffset = 0;
    ::anofox::onnxread::Graph graph;
    std::unique_ptr<::anofox::ggml_adapter::GgmlExecutor> executor;
    int executionThreads = 1;
    // Only used in profiling mode. Move serialization just outside Run so we
    // can separate queue wait from service time without modifying the adapter.
    // The adapter's own mutex is then uncontended. Normal runs use it directly.
    std::mutex profileMutex;

    Impl(const std::string &model, const std::string &path) : weights(path) {
        const uint16_t endian = 1;
        if (*reinterpret_cast<const uint8_t *>(&endian) != 1) throw std::runtime_error("NER requires little-endian weights");
        uint64_t headerSize = 0;
        for (size_t i = 0; i < 8; ++i) headerSize |= uint64_t(weights.Data()[i]) << (8 * i);
        if (headerSize > weights.Size() - 8 || headerSize > 100 * 1024 * 1024) {
            throw std::runtime_error("Invalid safetensors header length");
        }
        dataOffset = 8 + static_cast<size_t>(headerSize);
        header = Parse(reinterpret_cast<const char *>(weights.Data() + 8), headerSize);
        if (Text(Field(Field(yyjson_doc_get_root(header.get()), "__metadata__"), "format")) != "anofox-ner-weights-v2") {
            throw std::runtime_error("Unsupported NER safetensors format");
        }
        const auto bundledGraph = NERGetBundledResource(model + "/graph.onnx");
        const auto bundledMap = NERGetBundledResource(model + "/tensor_map.json");
        if (!bundledGraph.data || !bundledMap.data) throw std::runtime_error("Missing embedded NER resources: " + model);
        graph = ::anofox::onnxread::ParseModelBytes(reinterpret_cast<const uint8_t *>(bundledGraph.data), bundledGraph.size, model);
        mapping = Parse(bundledMap.data, bundledMap.size);
        auto root = yyjson_doc_get_root(mapping.get());
        auto version = Field(root, "format_version");
        if (!yyjson_is_int(version) || yyjson_get_sint(version) != 2 ||
            yyjson_obj_size(Field(root, "initializers")) != graph.initializers.size()) {
            throw std::runtime_error("Invalid NER tensor map format/count");
        }
        // Validate every initializer before the executor can read any weight.
        std::vector<std::pair<size_t, size_t>> ranges;
        for (const auto &tensor : graph.initializers) {
            Lookup(tensor.name, tensor.dims);
            auto entry = Field(Field(root, "initializers"), tensor.name);
            auto stored = Field(yyjson_doc_get_root(header.get()), Text(Field(entry, "key")));
            const auto offsets = Shape(Field(stored, "data_offsets"));
            ranges.emplace_back(offsets[0], offsets[1]);
        }
        std::sort(ranges.begin(), ranges.end());
        for (size_t i = 1; i < ranges.size(); ++i) {
            if (ranges[i].first < ranges[i - 1].second) throw std::runtime_error("Overlapping NER weight ranges");
        }
        ::anofox::ggml_adapter::GgmlExecutorConfig config;
        config.threads = ::anofox::ggml_adapter::PhysicalCpuCores();
        executionThreads = (std::min)((std::max)(config.threads, 1), 256); // adapter's clamp
        config.batch_invariant = true;
        config.weight_type = ::anofox::ggml_adapter::WeightType::Q8_0;
        config.gather_weight_type = ::anofox::ggml_adapter::WeightType::F32;
        config.weights = [this](const std::string &name, const std::vector<int64_t> &dims) { return Lookup(name, dims); };
        executor = std::make_unique<::anofox::ggml_adapter::GgmlExecutor>(graph, config);
        executor->PreloadWeights();
        AnofoxTrace(AnofoxLogLevel::Info, "ner: ggml loaded " + model + " with " + std::to_string(config.threads) +
                    " physical-core threads, packed q8_0/q6_K weights (" +
                    std::to_string(executor->ResidentWeightBytes()) + " bytes)");
    }

    ::anofox::ggml_adapter::ExternalWeight Lookup(const std::string &name, const std::vector<int64_t> &dims) const {
        using namespace ::anofox::ggml_adapter;
        const auto entry = Field(Field(yyjson_doc_get_root(mapping.get()), "initializers"), name);
        const auto key = Text(Field(entry, "key"));
        auto root = yyjson_doc_get_root(header.get());
        const auto tensor = Field(root, key);
        const auto metadataText = Text(Field(Field(root, "__metadata__"), "tensor:" + key));
        const auto doc = Parse(metadataText.data(), metadataText.size());
        auto meta = yyjson_doc_get_root(doc.get());
        const auto type = Text(Field(meta, "ggml_type"));
        const bool transposed = Boolean(Field(meta, "transposed"));
        if (Shape(Field(meta, "logical_shape")) != dims || Shape(Field(entry, "logical_shape")) != dims ||
            Text(Field(entry, "ggml_type")) != type || Boolean(Field(entry, "transposed")) != transposed) {
            throw std::runtime_error(name + ": NER weight metadata mismatch");
        }
        size_t count = 1;
        for (auto dim : dims) {
            if (dim <= 0 || count > SIZE_MAX / static_cast<size_t>(dim)) throw std::runtime_error(name + ": invalid shape");
            count *= static_cast<size_t>(dim);
        }
        const auto offsets = Shape(Field(tensor, "data_offsets"));
        if (offsets.size() != 2 || offsets[0] > offsets[1] || static_cast<size_t>(offsets[1]) > weights.Size() - dataOffset) {
            throw std::runtime_error(name + ": invalid byte range");
        }
        const auto bytes = weights.Data() + dataOffset + offsets[0];
        const size_t length = offsets[1] - offsets[0];
        const auto shape = Shape(Field(tensor, "shape"));
        const auto dtype = Text(Field(tensor, "dtype"));
        ExternalWeight weight;
        weight.count = count;
        weight.transposed = transposed;
        if (type == "q6_K" || type == "q8_0") {
            const size_t block = type == "q6_K" ? 256 : 32;
            const size_t packed = type == "q6_K" ? 210 : 34;
            if (dims.size() != 2 || (type == "q6_K" && transposed) ||
                static_cast<size_t>(dims[transposed ? 0 : 1]) % block || count % block || count / block > SIZE_MAX / packed ||
                dtype != "U8" || length != count / block * packed || shape != std::vector<int64_t>{static_cast<int64_t>(length)}) {
                throw std::runtime_error(name + ": invalid packed NER tensor");
            }
            weight.weight_type = type == "q6_K" ? WeightType::Q6_K : WeightType::Q8_0;
            weight.bytes = bytes;
            weight.byte_size = length;
        } else {
            if (type != "f32" || dtype != "F32" || transposed || count > SIZE_MAX / 4 || length != count * 4 ||
                reinterpret_cast<uintptr_t>(bytes) % alignof(float) || shape != dims) {
                throw std::runtime_error(name + ": invalid float NER tensor");
            }
            weight.data = reinterpret_cast<const float *>(bytes);
        }
        return weight;
    }
};

NERGgmlModel::NERGgmlModel(const std::string &model, const std::string &weights)
    : impl_(std::make_unique<Impl>(model, weights)) {}
NERGgmlModel::~NERGgmlModel() = default;

int NERGgmlModel::ExecutionThreadCount() const {
    return impl_->executionThreads;
}

std::vector<float> NERGgmlModel::Run(const std::vector<int64_t> &ids, bool tokenTypes, size_t labels) {
    return RunBatch(ids, {ids.size()}, ids.size(), tokenTypes, labels);
}

std::vector<float> NERGgmlModel::RunBatch(const std::vector<int64_t> &ids, const std::vector<size_t> &lengths,
                                        size_t tokens, bool tokenTypes, size_t labels) {
    using namespace ::anofox::ggml_adapter;
    NERInterruptScope::Check();
    const size_t batch = lengths.size();
    if (batch == 0 || batch > 32 || tokens < 2 || tokens > NER_WINDOW_TOKENS || labels == 0 ||
        ids.size() != batch * tokens) {
        throw std::runtime_error("Invalid ggml NER batch dimensions");
    }
    GgmlRunOptions options;
    const std::vector<int64_t> shape = {static_cast<int64_t>(batch), static_cast<int64_t>(tokens)};
    options.int_inputs["input_ids"] = {shape, ids};
    std::vector<int64_t> mask(ids.size(), 0);
    for (size_t row = 0; row < batch; ++row) {
        if (lengths[row] < 2 || lengths[row] > tokens) {
            throw std::runtime_error("Invalid ggml NER sequence length");
        }
        std::fill_n(mask.begin() + row * tokens, lengths[row], 1);
    }
    options.int_inputs["attention_mask"] = {shape, std::move(mask)};
    if (tokenTypes) options.int_inputs["token_type_ids"] = {shape, std::vector<int64_t>(ids.size(), 0)};
    // One shared executor serializes compilation, the shape cache, activation
    // arena and execution. Callers own inputs and returned buffers; no worker
    // gets its own weight copy or activation arena. Physical-core threads are
    // used inside the executor, without nested parallel model sessions.
    HostTensors outputs;
    if (NERProfileEnabled()) {
        const auto start = NERProfileMicros();
        std::unique_lock<std::mutex> lock(impl_->profileMutex);
        const auto acquired = NERProfileMicros();
        const auto compilesBefore = impl_->executor->CompileCount();
        outputs = impl_->executor->Run({}, options);
        const auto end = NERProfileMicros();
        const auto compiles = impl_->executor->CompileCount() - compilesBefore;
        lock.unlock();
        size_t validTokens = 0;
        for (auto length : lengths) validTokens += length;
        std::fprintf(stderr, "anofox_ner_profile {\"event\":\"executor\",\"worker\":%zu,"
                             "\"start_us\":%lld,\"wait_us\":%lld,\"execute_us\":%lld,"
                             "\"batch\":%zu,\"tokens\":%zu,\"valid_tokens\":%zu,\"threads\":%d,\"compiles\":%zu}\n",
                     NERProfileWorker(), static_cast<long long>(start), static_cast<long long>(acquired - start),
                     static_cast<long long>(end - acquired), batch, tokens, validTokens, ExecutionThreadCount(), compiles);
    } else {
        outputs = impl_->executor->Run({}, options);
    }
    NERInterruptScope::Check();
    auto &logits = outputs.at("logits");
    if (logits.shape != std::vector<int64_t>{static_cast<int64_t>(batch), static_cast<int64_t>(tokens),
                                           static_cast<int64_t>(labels)} ||
        logits.data.size() != batch * tokens * labels ||
        !std::all_of(logits.data.begin(), logits.data.end(), [](float v) { return std::isfinite(v); })) {
        throw std::runtime_error("Invalid ggml NER logits");
    }
    return std::move(logits.data);
}

} // namespace anofox
} // namespace duckdb
