#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace duckdb {
class ClientContext;
class ExtensionLoader;
namespace anofox {

struct TextArtifact {
    std::string name;
    std::string sha256;
    uint64_t size;
};

// One immutable catalog for every task. NER's decoding metadata is retained so
// its labels are still generated from the verified config, never inferred.
struct TextModelMetadata {
    std::string name;
    std::string task;
    std::string revision;
    std::string format;
    std::string base_url;
    std::string licence;
    std::vector<std::string> languages;
    size_t model_size_mb;
    std::vector<std::string> labels;
    bool uses_token_type_ids;
    std::vector<TextArtifact> files;
};

inline constexpr const char *NER_MODEL_FAMILY_BASE_URL =
    "https://huggingface.co/datazoo/anofox-ner-models/resolve/bb5d15af973cc2870c71599b4ef86c03543bb6af/";
const std::vector<TextModelMetadata> &GetTextModels();
const TextModelMetadata *FindTextModel(const std::string &name);
std::string TextModelNames(const std::string &task = "");
std::filesystem::path TextModelDir(const TextModelMetadata &model);
bool TextModelAssetsOnDisk(const TextModelMetadata &model, const std::filesystem::path &directory);
std::string VerifyArtifact(const std::string &path, const TextArtifact &artifact);
std::string DownloadToFileAtomic(const std::string &url, const std::string &dest, const TextArtifact &artifact);
// An empty base uses the model family's pinned revision. Explicit calls bypass
// auto_download. Returns an error without publishing any unverified file.
std::string TextModelProvisioningHint(const TextModelMetadata &model, bool auto_download = true,
                                      const std::string &override_base = "");
std::string DownloadTextModel(const TextModelMetadata &model, const std::filesystem::path &directory,
                              const std::string &base, std::function<void(const std::string &)> progress = {});
std::string TextRuntimeUnavailableReason();

// Nested caller scopes; pool workers never retain a ClientContext pointer.
class TextInterruptScope {
public:
    explicit TextInterruptScope(ClientContext *context);
    ~TextInterruptScope();
    TextInterruptScope(const TextInterruptScope &) = delete;
    TextInterruptScope &operator=(const TextInterruptScope &) = delete;
    static void Check();
    static ClientContext *Context();
    static bool IsInterrupted() noexcept;
    static int ThreadBudget();
private:
    ClientContext *previous_;
};

// Acquires a runtime lock while honoring the current caller interrupt scope.
std::unique_lock<std::mutex> LockInterruptibly(std::mutex &mutex);

// Batch must be the leading dimension (-1); -2 substitutes token length.
// All remaining dimensions are positive constants. Supports [B,T,L], [B,D],
// [B,1], etc., with exact shape/size checks before distributing pooled results.
struct TextOutputSpec {
    std::string name;
    std::vector<int64_t> shape;
    std::vector<int64_t> Resolve(size_t batch, size_t tokens) const;
    size_t ElementsPerRow(size_t tokens) const;
    bool operator==(const TextOutputSpec &other) const {
        return this == &other || (name == other.name && shape == other.shape);
    }
};

struct TextIntInput {
    std::vector<int64_t> shape;
    std::vector<int64_t> values;
};

struct TextModelResources {
    const char *graph;
    size_t graph_size;
    const char *tensor_map;
    size_t tensor_map_size;
    std::string weights_format;
    size_t max_tokens;
    // NER retains automatic q8 projections; task exports can preserve fp32.
    bool quantize_f32_weights = true;
    bool exact_batch_invariance = true;
    // Appended after exact_batch_invariance so existing positional aggregate
    // initializers (e.g. text_embed) keep F32 gather tables and default pool policy.
    // false keeps F32 gather tables (NER and embeddings); true selects Q8_0.
    bool quantize_gather_weights = false;
    // Compiled graph shapes kept per executor (each retains an activation arena).
    size_t cache_entries = 8;
    // Use one executor fork with the full thread budget instead of splitting across
    // multiple single-thread executors (preferred for single-window graphs like GLiNER2).
    bool single_executor = false;
};

// Pool policy is independent of host discovery; budget is already capped to
// the SQL thread setting and available physical cores by ThreadBudget().
inline int TextPoolIntraThreads(int budget, bool parallelRows) {
    return !parallelRows && budget >= 8 ? 2 : 1;
}
inline int TextPoolSlots(int budget, bool parallelRows) {
    const int available = budget / TextPoolIntraThreads(budget, parallelRows);
    const int limit = parallelRows ? 8 : 4;
    return available < limit ? available : limit;
}

// Owns mapped safetensors, parsed immutable graph and Fork-based executor pool.
// Resource byte views are consumed during construction and need not outlive it.
class TextGgmlModel {
public:
    TextGgmlModel(const std::string &model, const std::string &weights, const TextModelResources &resources,
                  std::function<void(size_t)> recordBatch = {});
    ~TextGgmlModel();
    TextGgmlModel(const TextGgmlModel &) = delete;
    TextGgmlModel &operator=(const TextGgmlModel &) = delete;
    // Synchronous: every submitted job is drained before returning or throwing.
    // Queued jobs share an owned immutable copy of the output specification.
    std::vector<float> RunBatch(const std::vector<int64_t> &ids, const std::vector<size_t> &lengths,
                               size_t tokens, bool tokenTypes, const TextOutputSpec &output,
                               const std::vector<int64_t> *segmentIds = nullptr, bool coalesce = true);
    // Synchronous execution for graphs with INT64 inputs (which fold shapes/values
    // into the compile signature) and multiple float outputs.
    std::map<std::string, std::vector<float>> RunIntBatch(
        const std::map<std::string, TextIntInput> &intInputs,
        const std::vector<std::string> &outputNames,
        bool trimAfterRun = false);
    int ExecutionThreadCount() const;
    int PeakExecutionThreadCount() const;
    size_t CompileCount() const;
    // Advisory release of clean mapped pages; pointers and values stay valid.
    size_t ReleaseMappedPages() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// All filesystem failures return messages; cancellation throws InterruptException.
bool IsTextModelURL(const std::string &url);
std::string ResolveModelBase(const TextModelMetadata &model, const std::string &overrideBase);
void RequireTextExternalAccess(ClientContext &context, const std::string &operation);
void ValidateTextModel(const TextModelMetadata &model);
void RegisterTextFunctions(ExtensionLoader &loader);
} // namespace anofox
} // namespace duckdb
