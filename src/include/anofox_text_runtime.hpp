#pragma once

#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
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
// Same contract for bytes already in memory (a mapped weight file): empty on success.
std::string VerifyArtifactBytes(const uint8_t *data, size_t size, const TextArtifact &artifact);
// The model's .safetensors artifact, or nullptr if it has none.
const TextArtifact *FindTextWeightsArtifact(const TextModelMetadata &model);
// Downloads to a temporary sibling, verifies it and renames it over dest. An
// existing dest stays untouched on every failure. A null context falls back to
// the innermost TextInterruptScope; without either, PermissionException is thrown.
std::string DownloadToFileAtomic(ClientContext *context, const std::string &url, const std::string &dest,
                                 const TextArtifact &artifact);
// Callers without an explicit context: the innermost TextInterruptScope supplies
// it. With no scope at all only local file:// URLs are allowed (fail closed).
std::string DownloadToFileAtomic(const std::string &url, const std::string &dest, const TextArtifact &artifact);
// An empty base uses the model family's pinned revision. Explicit calls bypass
// auto_download. Returns an error without publishing any unverified file.
std::string TextModelProvisioningHint(const TextModelMetadata &model, bool auto_download = true,
                                      const std::string &override_base = "");
// Both overloads follow the context rules of DownloadToFileAtomic above.
std::string DownloadTextModel(ClientContext *context, const TextModelMetadata &model,
                              const std::filesystem::path &directory, const std::string &base,
                              std::function<void(const std::string &)> progress = {});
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

// Weights artifact that a model constructor on this thread must verify, for callers
// whose own interface has no parameter for it. The artifact must outlive the scope.
class TextExpectedWeightsScope {
public:
    explicit TextExpectedWeightsScope(const TextArtifact *artifact);
    ~TextExpectedWeightsScope();
    TextExpectedWeightsScope(const TextExpectedWeightsScope &) = delete;
    TextExpectedWeightsScope &operator=(const TextExpectedWeightsScope &) = delete;
    static const TextArtifact *Current();
private:
    const TextArtifact *previous_;
};

// Mapped weights that do not match their registered size or SHA-256.
class TextArtifactError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Counting semaphore whose waiters honor the caller's interrupt scope. A release
// wakes a waiter immediately; the 25 ms wait slices only bound the reaction to an interrupt.
class InterruptibleSemaphore {
public:
    class Permit {
    public:
        Permit() = default;
        Permit(Permit &&other) noexcept : owner_(std::exchange(other.owner_, nullptr)) {}
        Permit &operator=(Permit &&other) noexcept {
            if (this != &other) {
                Release();
                owner_ = std::exchange(other.owner_, nullptr);
            }
            return *this;
        }
        Permit(const Permit &) = delete;
        Permit &operator=(const Permit &) = delete;
        ~Permit() { Release(); }
        void Release() noexcept {
            if (auto *owner = std::exchange(owner_, nullptr)) owner->Release();
        }
        explicit operator bool() const noexcept { return owner_ != nullptr; }
    private:
        friend class InterruptibleSemaphore;
        explicit Permit(InterruptibleSemaphore *owner) noexcept : owner_(owner) {}
        InterruptibleSemaphore *owner_ = nullptr;
    };

    explicit InterruptibleSemaphore(size_t permits = 1);
    InterruptibleSemaphore(const InterruptibleSemaphore &) = delete;
    InterruptibleSemaphore &operator=(const InterruptibleSemaphore &) = delete;
    // Throws InterruptException, holding no permit, when the caller is interrupted.
    Permit Acquire();
    size_t Capacity() const noexcept { return capacity_; }
private:
    void Release() noexcept;
    const size_t capacity_;
    size_t available_;
    std::mutex mutex_;
    std::condition_variable cv_;
};

class InterruptibleMutex {
public:
    using LockGuard = InterruptibleSemaphore::Permit;
    LockGuard Lock() { return semaphore_.Acquire(); }
private:
    InterruptibleSemaphore semaphore_ {1};
};

// Acquires a runtime lock while honoring the current caller interrupt scope.
inline auto LockInterruptibly(InterruptibleMutex &mutex) { return mutex.Lock(); }
// A std::mutex cannot signal its waiters, so this one polls with a growing back-off.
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
// Setting anofox_tab_text_max_workers: upper bound of the workers per text pool.
inline constexpr int DEFAULT_TEXT_MAX_WORKERS = 8;
inline constexpr int MAX_TEXT_MAX_WORKERS = 64;
// Idempotent; called by text_embed::RegisterEmbedOptions.
void RegisterTextRuntimeOptions(ExtensionLoader &loader);
// Setting of the given context, else of the innermost TextInterruptScope, else the default.
int TextMaxWorkers(ClientContext *context = nullptr);
// Pools that may run two native threads per executor get half the executors.
inline int TextPoolSlots(int budget, bool parallelRows, int maxWorkers = DEFAULT_TEXT_MAX_WORKERS) {
    const int clamped = (std::max)(1, (std::min)(MAX_TEXT_MAX_WORKERS, maxWorkers));
    const int available = (std::max)(1, budget / TextPoolIntraThreads(budget, parallelRows));
    const int limit = parallelRows ? clamped : (std::max)(1, clamped / 2);
    return available < limit ? available : limit;
}

// Owns mapped safetensors, parsed immutable graph and Fork-based executor pool.
// Resource byte views are consumed during construction and need not outlive it.
class TextGgmlModel {
public:
    // With expectedWeights the mapped bytes are verified before anything is parsed
    // from them; a mismatch throws TextArtifactError.
    TextGgmlModel(const std::string &model, const std::string &weights, const TextModelResources &resources,
                  std::function<void(size_t)> recordBatch = {}, const TextArtifact *expectedWeights = nullptr);
    ~TextGgmlModel();
    TextGgmlModel(const TextGgmlModel &) = delete;
    TextGgmlModel &operator=(const TextGgmlModel &) = delete;
    // Handle of a submitted batch. Jobs own copies of their inputs, so the handle may
    // be dropped at any time: jobs that have not started yet are then skipped.
    class PendingBatch {
    public:
        PendingBatch(PendingBatch &&other) noexcept;
        PendingBatch &operator=(PendingBatch &&other) noexcept;
        PendingBatch(const PendingBatch &) = delete;
        PendingBatch &operator=(const PendingBatch &) = delete;
        ~PendingBatch();
        // Waits for the row-major outputs; callable once. An interrupt or a failed
        // part cancels the jobs that have not started and is rethrown.
        std::vector<float> Get();
    private:
        friend class TextGgmlModel;
        struct State;
        explicit PendingBatch(std::unique_ptr<State> state);
        std::unique_ptr<State> state_;
    };
    // Validates and queues a batch without waiting for it. Queued jobs share an
    // owned immutable copy of the output specification.
    PendingBatch SubmitBatch(const std::vector<int64_t> &ids, const std::vector<size_t> &lengths,
                             size_t tokens, bool tokenTypes, const TextOutputSpec &output,
                             const std::vector<int64_t> *segmentIds = nullptr, bool coalesce = true);
    // Synchronous form: SubmitBatch(...).Get().
    std::vector<float> RunBatch(const std::vector<int64_t> &ids, const std::vector<size_t> &lengths,
                               size_t tokens, bool tokenTypes, const TextOutputSpec &output,
                               const std::vector<int64_t> *segmentIds = nullptr, bool coalesce = true);
    // Synchronous execution for graphs with INT64 inputs (which fold shapes/values
    // into the compile signature) and multiple float outputs.
    std::map<std::string, std::vector<float>> RunIntBatch(
        const std::map<std::string, TextIntInput> &intInputs,
        const std::vector<std::string> &outputNames,
        bool trimAfterRun = false);
    // Executors that run batches concurrently; fixed at construction.
    int PoolSlotCount() const;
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
