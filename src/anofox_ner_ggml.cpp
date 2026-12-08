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
#include <condition_variable>
#include <list>
#include <future>
#include <thread>
#include <atomic>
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
    using Executor = ::anofox::ggml_adapter::GgmlExecutor;
    struct Job {
        std::vector<int64_t> ids;
        std::vector<size_t> lengths;
        size_t tokens, labels;
        bool tokenTypes;
        std::promise<std::vector<float>> promise;
        std::chrono::steady_clock::time_point submitted = std::chrono::steady_clock::now();
    };
    // Admission epochs prevent settings changes from mixing thread budgets.
    // Every admitted caller releases its lease after its queued work completes.
    std::mutex admissionMutex, queueMutex;
    std::condition_variable admissionChanged, queueChanged;
    size_t callers = 0;
    int budget = 0, intraThreads = 1;
    std::atomic<int> executionThreads {0}, activeThreads {0}, peakThreads {0};
    bool stopping = false;
    std::unique_ptr<Executor> weightsOwner;
    std::vector<std::unique_ptr<Executor>> executors;
    std::vector<std::thread> workers;
    std::list<std::shared_ptr<Job>> queue;
    std::function<void(size_t)> recordBatch;

    ~Impl() { Stop(); }

    void Stop() {
        {
            std::lock_guard<std::mutex> lock(queueMutex);
            stopping = true;
        }
        queueChanged.notify_all();
        for (auto &worker : workers) worker.join();
        workers.clear();
        executors.clear();
    }

    void Configure(int requested) {
        if (budget == requested) return;
        Stop(); // no admitted callers; old workers finish before the new budget starts
        budget = requested;
        intraThreads = budget >= 8 ? 2 : 1;
        const int slots = (std::min)(4, budget / intraThreads);
        stopping = false;
        peakThreads = 0;
        executionThreads = slots * intraThreads;
        try {
            for (int i = 0; i < slots; ++i) executors.push_back(weightsOwner->Fork(intraThreads));
            for (int i = 0; i < slots; ++i) workers.emplace_back([this, i] { Work(*executors[i]); });
        } catch (...) {
            Stop();
            budget = 0;
            throw;
        }
        AnofoxTrace(AnofoxLogLevel::Debug, "ner: execution budget=" + std::to_string(budget) +
                    " executors=" + std::to_string(slots) + " threads_each=" + std::to_string(intraThreads));
    }

    size_t BatchLimit(size_t tokens) const {
        // Divide both the window and token budgets, so even a short full batch
        // exposes work to every executor without expanding activation memory.
        return (std::min)(size_t(32) / executors.size(), size_t(1024) / executors.size() / tokens);
    }

    void Work(Executor &executor) {
        for (;;) {
            std::list<std::shared_ptr<Job>> jobs;
            size_t rows = 0;
            {
                std::unique_lock<std::mutex> lock(queueMutex);
                queueChanged.wait(lock, [&] { return stopping || !queue.empty(); });
                if (queue.empty()) return;
                const auto first = queue.front();
                const auto limit = BatchLimit(first->tokens);
                // A short bounded dwell lets independent callers fill a partial
                // batch; full batches and one-executor queries run immediately.
                if (!stopping && executors.size() > 1 && first->lengths.size() < limit) {
                    queueChanged.wait_until(lock, first->submitted + std::chrono::microseconds(500), [&] {
                        size_t available = 0;
                        for (const auto &job : queue) {
                            if (job->tokens == first->tokens && job->labels == first->labels && job->tokenTypes == first->tokenTypes)
                                available += job->lengths.size();
                        }
                        return stopping || available >= limit;
                    });
                    // Another worker may have consumed this queue while we waited.
                    if (queue.empty()) continue;
                    if (queue.front() != first) continue;
                }
                for (auto it = queue.begin(); it != queue.end();) {
                    const auto &job = *it;
                    if (job->tokens == first->tokens && job->labels == first->labels &&
                        job->tokenTypes == first->tokenTypes && rows + job->lengths.size() <= limit) {
                        rows += job->lengths.size();
                        const auto selected = it++;
                        jobs.splice(jobs.end(), queue, selected);
                    } else ++it;
                }
            }
            const auto start = NERProfileEnabled() ? NERProfileMicros() : 0;
            const int active = activeThreads.fetch_add(intraThreads) + intraThreads;
            auto peak = peakThreads.load();
            while (peak < active && !peakThreads.compare_exchange_weak(peak, active)) {}
            try {
                const auto &first = *jobs.front();
                using namespace ::anofox::ggml_adapter;
                HostTensors inputs;
                const std::vector<int64_t> shape {static_cast<int64_t>(rows), static_cast<int64_t>(first.tokens)};
                auto &ids = inputs["input_ids"];
                auto &mask = inputs["attention_mask"];
                ids.shape = mask.shape = shape;
                ids.data.reserve(rows * first.tokens);
                mask.data.reserve(rows * first.tokens);
                size_t valid = 0;
                for (const auto &job : jobs) {
                    // Vocabulary IDs (<2^24) and binary masks are exactly representable.
                    // HostTensors binds runtime data; int_inputs would fold values and recompile.
                    for (auto id : job->ids) {
                        if (id < 0 || id >= (1 << 24)) throw std::runtime_error("Invalid NER token ID");
                        ids.data.push_back(static_cast<float>(id));
                    }
                    for (auto length : job->lengths) {
                        mask.data.insert(mask.data.end(), length, 1.0f);
                        mask.data.insert(mask.data.end(), first.tokens - length, 0.0f);
                        valid += length;
                    }
                }
                if (first.tokenTypes) inputs["token_type_ids"] = {shape, std::vector<float>(rows * first.tokens, 0.0f)};
                const auto before = NERProfileEnabled() ? executor.CompileCount() : 0;
                auto outputs = executor.Run(inputs, {});
                auto &logits = outputs.at("logits");
                if (logits.shape != std::vector<int64_t>{static_cast<int64_t>(rows), static_cast<int64_t>(first.tokens),
                                                       static_cast<int64_t>(first.labels)} ||
                    logits.data.size() != rows * first.tokens * first.labels ||
                    !std::all_of(logits.data.begin(), logits.data.end(), [](float v) { return std::isfinite(v); }))
                    throw std::runtime_error("Invalid ggml NER logits");
                if (recordBatch) recordBatch(rows);
                if (NERProfileEnabled()) {
                    const auto end = NERProfileMicros();
                    const auto submitted = std::chrono::duration_cast<std::chrono::microseconds>(first.submitted.time_since_epoch()).count();
                    std::fprintf(stderr, "anofox_ner_profile {\"event\":\"executor\",\"worker\":%zu,"
                                 "\"start_us\":%lld,\"wait_us\":%lld,\"execute_us\":%lld,"
                                 "\"batch\":%zu,\"tokens\":%zu,\"valid_tokens\":%zu,\"threads\":%d,\"compiles\":%zu,"
                                 "\"budget\":%d,\"active_threads\":%d,\"batch_limit\":%zu}\n",
                                 NERProfileWorker(), static_cast<long long>(submitted), static_cast<long long>(start - submitted),
                                 static_cast<long long>(end - start), rows, first.tokens, valid, intraThreads,
                                 executor.CompileCount() - before, budget, active, BatchLimit(first.tokens));
                }
                size_t offset = 0;
                std::vector<std::vector<float>> parts;
                parts.reserve(jobs.size());
                for (const auto &job : jobs) {
                    const auto count = job->lengths.size() * job->tokens * job->labels;
                    parts.emplace_back(logits.data.begin() + offset, logits.data.begin() + offset + count);
                    offset += count;
                }
                // Finish allocating before fulfilling any promise, so an allocation
                // failure can be delivered to every member of the combined batch.
                size_t part = 0;
                for (const auto &job : jobs) job->promise.set_value(std::move(parts[part++]));
            } catch (...) {
                for (const auto &job : jobs) job->promise.set_exception(std::current_exception());
            }
            activeThreads.fetch_sub(intraThreads);
        }
    }

    Impl(const std::string &model, const std::string &path, std::function<void(size_t)> observer)
        : weights(path), recordBatch(std::move(observer)) {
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
        config.threads = 1; // weight owner never executes; siblings own bounded native pools
        config.batch_invariant = true;
        config.cache_entries = 8; // six token buckets plus bounded partial-batch shapes; one arena per executor
        config.weight_type = ::anofox::ggml_adapter::WeightType::Q8_0;
        config.gather_weight_type = ::anofox::ggml_adapter::WeightType::F32;
        config.weights = [this](const std::string &name, const std::vector<int64_t> &dims) { return Lookup(name, dims); };
        weightsOwner = std::make_unique<Executor>(graph, config);
        weightsOwner->PreloadWeights();
        AnofoxTrace(AnofoxLogLevel::Info, "ner: ggml loaded " + model + " with " + std::to_string(config.threads) +
                    " weight-owner thread, shared packed q8_0/q6_K weights (" +
                    std::to_string(weightsOwner->ResidentWeightBytes()) + " bytes)");
        Configure(NERInterruptScope::ThreadBudget());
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

NERGgmlModel::NERGgmlModel(const std::string &model, const std::string &weights,
                         std::function<void(size_t)> recordBatch)
    : impl_(std::make_unique<Impl>(model, weights, std::move(recordBatch))) {}
NERGgmlModel::~NERGgmlModel() = default;

int NERGgmlModel::ExecutionThreadCount() const {
    return impl_->executionThreads.load();
}

int NERGgmlModel::PeakExecutionThreadCount() const {
    return impl_->peakThreads.load();
}

size_t NERGgmlModel::CompileCount() const {
    std::lock_guard<std::mutex> lock(impl_->admissionMutex);
    size_t count = 0;
    for (const auto &executor : impl_->executors) count += executor->CompileCount();
    return count;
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
    for (auto length : lengths) {
        if (length < 2 || length > tokens) throw std::runtime_error("Invalid ggml NER sequence length");
    }
    {
        std::unique_lock<std::mutex> lock(impl_->admissionMutex);
        const auto requested = NERInterruptScope::ThreadBudget();
        while (impl_->callers && impl_->budget != requested) {
            impl_->admissionChanged.wait_for(lock, std::chrono::milliseconds(10));
            NERInterruptScope::Check();
        }
        impl_->Configure(requested);
        ++impl_->callers;
    }
    struct Lease {
        Impl &impl;
        ~Lease() {
            std::lock_guard<std::mutex> lock(impl.admissionMutex);
            --impl.callers;
            impl.admissionChanged.notify_all();
        }
    } lease {*impl_};
    std::vector<std::future<std::vector<float>>> results;
    std::list<std::shared_ptr<Impl::Job>> submitted;
    const auto limit = impl_->BatchLimit(tokens);
    for (size_t row = 0; row < batch; row += limit) {
        const auto end = (std::min)(batch, row + limit);
        auto job = std::make_shared<Impl::Job>();
        job->ids.assign(ids.begin() + row * tokens, ids.begin() + end * tokens);
        job->lengths.assign(lengths.begin() + row, lengths.begin() + end);
        job->tokens = tokens;
        job->labels = labels;
        job->tokenTypes = tokenTypes;
        results.push_back(job->promise.get_future());
        submitted.push_back(std::move(job));
    }
    {
        std::lock_guard<std::mutex> lock(impl_->queueMutex);
        // All potentially throwing allocations precede publication of any job.
        impl_->queue.splice(impl_->queue.end(), submitted);
    }
    impl_->queueChanged.notify_all();
    std::vector<float> logits;
    std::exception_ptr error;
    // Drain every submitted job before releasing the configuration lease, even
    // on failure. No worker holds caller buffers or a DuckDB client context.
    for (auto &result : results) {
        try {
            auto part = result.get();
            logits.insert(logits.end(), part.begin(), part.end());
        } catch (...) { error = std::current_exception(); }
    }
    NERInterruptScope::Check();
    if (error) std::rethrow_exception(error);
    return logits;
}

} // namespace anofox
} // namespace duckdb
