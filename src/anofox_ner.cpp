#include "anofox_text_settings.hpp"
#include "anofox_statement_settings.hpp"
#include "anofox_ner.hpp"
#include "anofox_ner_ggml.hpp"
#include "anofox_ner_profile.hpp"
#include "anofox_ggml_adapter/cpu_support.hpp"
#include "anofox_ggml_adapter/devices.hpp"
#include "anofox_raii.hpp"
#include "anofox_trace.hpp"
#include "yyjson.hpp"
#include "duckdb.hpp"

#include <fstream>
#include <sstream>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <cctype>
#include <thread>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <system_error>
#include <array>

#if HAVE_SENTENCEPIECE
#include <sentencepiece_processor.h>
#include <sentencepiece.pb.h>
#endif

using namespace duckdb_yyjson;

namespace duckdb {
namespace anofox {

static const ModelMetadata *GetModelMetadata(const std::string &name) {
    const auto *model = FindTextModel(name);
    return model && model->task == "ner" ? model : nullptr;
}
static std::string GetValidModelNames() { return TextModelNames("ner"); }

/**
 * One-line description of every model for the anofox_tab_text_ner_model setting:
 * "distilbert-en (en, 66 MB, Apache-2.0), ..."
 */
static std::string DescribeSupportedModels() {
    std::string result;
    for (const auto &model : GetTextModels()) {
        if (model.task != "ner") continue;
        if (!result.empty()) {
            result += "; ";
        }
        std::string languages;
        for (const auto &language : model.languages) {
            languages += (languages.empty() ? "" : " ") + language;
        }
        result += model.name + " (" + languages + ", " + std::to_string(model.model_size_mb) + " MB, " +
                  model.licence + ")";
    }
    return result;
}

namespace {
// A caller-local selection event preserves legacy retry reporting even for SET
// of the same model/device value. It never mutates a loaded-model cache entry.
struct NERSelectionEvents : ClientContextState { std::atomic<uint64_t> revision {0}; };
void NoteSelectionSet(ClientContext &context) {
    context.registered_state->GetOrCreate<NERSelectionEvents>("anofox.text.ner.selection")->revision.fetch_add(1);
}
struct NERCallerSettings {
    std::string model = NER_DEFAULT_MODEL, base, device = "AUTO";
    bool autoDownload = true, required = false;
    size_t cacheSize = NERModelManager::DEFAULT_CACHE_SIZE;
    uint64_t selectionRevision = 0;
};
// One immutable snapshot per statement, shared by all of its chunks and threads
std::shared_ptr<const NERCallerSettings> CallerSettings() {
    auto context = TextInterruptScope::Context();
    return StatementSettingsShared<NERCallerSettings>(context, "anofox.text.ner.settings", [context] {
        NERCallerSettings settings;
        if (!context) return settings;
        settings.selectionRevision = context->registered_state->GetOrCreate<NERSelectionEvents>("anofox.text.ner.selection")->revision.load();
        Value value;
        auto get = [&](const char *name) { return duckdb_compat::TryGetContextSetting(*context, name, value) && !value.IsNull(); };
        if (get("anofox_tab_text_ner_model")) settings.model = StringValue::Get(value);
        if (get("anofox_tab_text_model_base_url")) settings.base = StringValue::Get(value);
        if (get("anofox_ner_device")) settings.device = StringValue::Get(value);
        if (get("anofox_tab_text_auto_download")) settings.autoDownload = BooleanValue::Get(value);
        if (get("anofox_ner_required")) settings.required = BooleanValue::Get(value);
        if (get("anofox_tab_text_cache_size")) settings.cacheSize = static_cast<size_t>(BigIntValue::Get(value));
        return settings;
    });
}
struct NERCallerModels : ClientContextState {
    std::mutex mutex;
    std::unordered_map<std::string, std::unique_ptr<NERModelManager>> models;
};
// Only successfully loaded immutable resources are published process-wide.
// Settings, failures and typed result caches belong to the calling connection.
struct NERLoadedEntry {
    std::mutex mutex;
    std::shared_ptr<NERGgmlModel> model;
    std::shared_ptr<ITokenizer> tokenizer;
    std::shared_ptr<std::atomic<uint64_t>> maxBatch = std::make_shared<std::atomic<uint64_t>>(0);
};
std::shared_ptr<NERLoadedEntry> LoadedEntry(const ModelMetadata &metadata) {
    static std::mutex mutex;
    static std::unordered_map<std::string, std::shared_ptr<NERLoadedEntry>> models;
    std::lock_guard<std::mutex> lock(mutex);
    auto &entry = models[metadata.name + "@" + metadata.revision];
    if (!entry) entry = std::make_shared<NERLoadedEntry>();
    return entry;
}
}

// ============================================================================
// WordPieceTokenizer Implementation
// ============================================================================

WordPieceTokenizer::WordPieceTokenizer() = default;
WordPieceTokenizer::~WordPieceTokenizer() = default;

bool WordPieceTokenizer::Load(const std::string &vocab_path) {
    AnofoxTrace(AnofoxLogLevel::Debug, "ner: Loading WordPiece vocabulary: " + vocab_path);
    std::ifstream file(vocab_path);
    if (!file) return false;
    std::unordered_map<std::string, int> vocab;
    std::string token;
    int id = 0;
    while (std::getline(file, token)) {
        if (!token.empty() && token.back() == '\r') token.pop_back();
        if (token.empty() || !vocab.emplace(token, id++).second) {
            AnofoxTrace(AnofoxLogLevel::Error, "ner: empty or duplicate vocabulary token");
            return false;
        }
    }
    if (file.bad()) return false;
    for (const auto *special : {"[CLS]", "[SEP]", "[UNK]", "[PAD]"}) {
        if (!vocab.count(special)) {
            AnofoxTrace(AnofoxLogLevel::Error, std::string("ner: vocabulary missing ") + special);
            return false;
        }
    }
    cls_token_id_ = vocab.at("[CLS]");
    sep_token_id_ = vocab.at("[SEP]");
    unk_token_id_ = vocab.at("[UNK]");
    vocab_ = std::move(vocab);
    AnofoxTrace(AnofoxLogLevel::Info, "ner: Loaded " + std::to_string(vocab_.size()) + " WordPiece tokens");
    return true;
}

int64_t WordPieceTokenizer::SequenceEndTokenId() const {
    return sep_token_id_;
}

int WordPieceTokenizer::TokenToId(const std::string &token) const {
    auto it = vocab_.find(token);
    if (it != vocab_.end()) {
        return it->second;
    }
    return unk_token_id_;
}

TokenizedInput WordPieceTokenizer::Encode(const std::string &text) const {
    NERTokenizationProfile profile;
    // All per-call state lives in `result`; this method only reads the shared
    // vocabulary, so concurrent Encode() calls are safe (issue #50)
    TokenizedInput result;

    if (vocab_.empty()) {
        AnofoxTrace(AnofoxLogLevel::Warn, "ner: Vocabulary not loaded, cannot encode");
        return result;
    }

    // Add [CLS] token
    result.ids.push_back(cls_token_id_);
    result.offsets.push_back({0, 0});  // CLS has no text position

    // Tokenize text into words (ASCII-focused splitting, see BasicWordSplit)
    std::vector<std::string> words = BasicWordSplit(text);

    // Track position in original text
    size_t text_pos = 0;

    for (const auto &word : words) {
        // Find word position in original text
        size_t word_start = text.find(word, text_pos);
        if (word_start == std::string::npos) {
            word_start = text_pos;  // Fallback
        }
        text_pos = word_start + word.size();

        // A word longer than max_input_chars_per_word is one [UNK], as in the
        // reference tokenizer. Without the limit the longest-match search
        // below is cubic in the word length: a base64 attachment or a long
        // token without spaces took minutes.
        size_t char_count = 0;
        for (unsigned char c : word) {
            char_count += (c & 0xC0) != 0x80 ? 1 : 0;
        }
        if (char_count > max_input_chars_per_word_) {
            result.ids.push_back(unk_token_id_);
            result.offsets.push_back({word_start, word_start + word.size()});
            continue;
        }

        // Apply WordPiece tokenization to each word
        size_t start = 0;
        bool first_subword = true;

        while (start < word.size()) {
            std::string prefix = first_subword ? "" : "##";
            size_t end = word.size();
            bool found = false;

            // Try to find longest matching subword in vocabulary
            while (end > start) {
                std::string subword = prefix + word.substr(start, end - start);
                auto it = vocab_.find(subword);
                if (it != vocab_.end()) {
                    result.ids.push_back(it->second);
                    // Calculate byte offsets for this subword
                    size_t byte_start = word_start + start;
                    size_t byte_end = word_start + end;
                    result.offsets.push_back({byte_start, byte_end});
                    start = end;
                    found = true;
                    break;
                }
                --end;
            }

            if (!found) {
                // No matching subword found, use [UNK]
                result.ids.push_back(unk_token_id_);
                result.offsets.push_back({word_start + start, word_start + start + 1});
                ++start;
            }

            first_subword = false;
        }
    }

    // Add [SEP] token
    result.ids.push_back(sep_token_id_);
    result.offsets.push_back({text.size(), text.size()});  // SEP has no text position

    return result;
}

// ============================================================================
// SentencePieceTokenizer Implementation
// ============================================================================

#if HAVE_SENTENCEPIECE

SentencePieceTokenizer::SentencePieceTokenizer()
    : processor_(std::make_unique<::sentencepiece::SentencePieceProcessor>()) {
}

SentencePieceTokenizer::~SentencePieceTokenizer() = default;

bool SentencePieceTokenizer::Load(const std::string &model_path) {
    AnofoxTrace(AnofoxLogLevel::Debug, "ner: Loading SentencePiece model from: " + model_path);

    auto status = processor_->Load(model_path);
    if (!status.ok()) {
        AnofoxTrace(AnofoxLogLevel::Error,
                    "ner: Failed to load SentencePiece model: " + std::string(status.message()));
        return false;
    }

    AnofoxTrace(AnofoxLogLevel::Info,
                "ner: Loaded SentencePiece model with " +
                std::to_string(processor_->GetPieceSize()) + " tokens");
    return true;
}

bool SentencePieceTokenizer::IsLoaded() const {
    return processor_ && processor_->GetPieceSize() > 0;
}

TokenizedInput SentencePieceTokenizer::Encode(const std::string &text) const {
    // All per-call state lives in `result`; the SentencePiece processor is
    // only read, so concurrent Encode() calls are safe (issue #50)
    TokenizedInput result;

    if (!IsLoaded() || text.empty()) {
        return result;
    }

    // Tokenize using SentencePiece
    std::vector<int> piece_ids;
    auto status = processor_->Encode(text, &piece_ids);
    if (!status.ok()) {
        AnofoxTrace(AnofoxLogLevel::Error,
                    "ner: SentencePiece encoding error: " + std::string(status.message()));
        return result;
    }

    // Convert to int64_t and add special tokens
    // XLM-RoBERTa format: <s> tokens </s>
    result.ids.reserve(piece_ids.size() + 2);
    result.offsets.reserve(piece_ids.size() + 2);

    // Add <s> (BOS) token
    result.ids.push_back(BOS_TOKEN_ID);
    result.offsets.push_back(std::make_pair(size_t(0), size_t(0)));  // BOS has no text position

    // Get pieces with their byte offsets
    ::sentencepiece::SentencePieceText spt;
    status = processor_->Encode(text, &spt);
    if (!status.ok()) {
        // Fallback: use the piece_ids without offsets
        for (int pid : piece_ids) {
            result.ids.push_back(static_cast<int64_t>(pid));
            result.offsets.push_back(std::make_pair(size_t(0), size_t(0)));  // No offset info available
        }
    } else {
        // Use proper offsets from SentencePieceText
        for (int i = 0; i < spt.pieces_size(); ++i) {
            const auto &piece = spt.pieces(i);
            result.ids.push_back(static_cast<int64_t>(piece.id()));
            result.offsets.push_back(std::make_pair(static_cast<size_t>(piece.begin()),
                                                    static_cast<size_t>(piece.end())));
        }
    }

    // Add </s> (EOS) token
    result.ids.push_back(EOS_TOKEN_ID);
    result.offsets.push_back(std::make_pair(text.size(), text.size()));  // EOS has no text position

    return result;
}

#endif  // HAVE_SENTENCEPIECE

// ============================================================================
// NERModelManager Implementation
// ============================================================================

NERModelManager::NERModelManager(const std::string &name)
    : result_cache_(std::make_unique<LRUCache<std::string, std::vector<NEREntity>>>(DEFAULT_CACHE_SIZE)) {
    current_model_name_ = name;
    const auto refusal = ::anofox::ggml_adapter::UnsupportedCpuReason();
    status_.store(refusal.empty() ? NERStatus::NOT_LOADED : NERStatus::NOT_AVAILABLE);
    status_message_ = refusal.empty() ? "ggml available, model not loaded" : refusal;
}

NERModelManager& NERModelManager::Instance() {
    auto context = TextInterruptScope::Context();
    if (!context) { static NERModelManager native; return native; }
    return *StatementSettings<NERModelManager *>(context, "anofox.text.ner.manager", [context] {
        const auto selected = CallerSettings()->model;
        const auto *metadata = GetModelMetadata(selected);
        if (!metadata) throw InternalException("text: missing NER registry entry: " + selected);
        auto state = context->registered_state->GetOrCreate<NERCallerModels>("anofox.text.ner.models");
        std::lock_guard<std::mutex> lock(state->mutex);
        auto &entry = state->models[selected + "@" + metadata->revision];
        if (!entry) entry.reset(new NERModelManager(selected));
        return entry.get();
    });
}

bool NERModelManager::IsAvailable() const {
#if HAVE_NER_GGML
    return status_.load() == NERStatus::LOADED;
#else
    return false;
#endif
}

void NERModelManager::SetStatusMessage(const std::string &message) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    status_message_ = message;
}

std::string NERModelManager::GetStatusMessage() const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    return status_message_;
}

static std::string NotDownloadedMessage(const ModelMetadata &metadata, const std::filesystem::path &model_dir) {
    return "NER model not downloaded: anofox_tab_text_auto_download is false. "
           "SET anofox_tab_text_auto_download = true to download it from Hugging Face, "
           "or call text_download_model('" + metadata.name + "'), or place " + std::string("model.q8_0.safetensors, vocab.txt and config.json") + " in " + model_dir.string();
}

NERStatusSnapshot NERModelManager::GetStatusSnapshot() const {
    NERStatusSnapshot snapshot;
    snapshot.max_batch_size = max_batch_size_->load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        snapshot.status = status_.load();
        snapshot.message = status_message_;
        snapshot.model_path = model_path_;
        snapshot.model_name = current_model_name_;
        snapshot.device = TextInterruptScope::Context() ? CallerSettings()->device : device_name_;
        // Preserve the retry status without mutating a manager from SET callbacks.
        if (snapshot.status == NERStatus::FAILED && (snapshot.device != device_name_ ||
            (TextInterruptScope::Context() && CallerSettings()->selectionRevision != selection_revision_))) {
            snapshot.status = NERStatus::NOT_LOADED;
            snapshot.message = "Selection set; the next detection retries model loading";
        }
    }
    snapshot.selected_model_name = current_model_name_;
    if (snapshot.model_path.empty()) {
        snapshot.model_path = DefaultModelPath();
    }
#if HAVE_NER_GGML
    // Before the first detection the model is NOT_LOADED. When auto download
    // is off and the assets are not on disk, the first detection will not
    // load it either: report NOT_DOWNLOADED right away instead of after the
    // first (silently NER-less) query. The stored status is left alone so
    // placing the files on disk still lets the next detection load them.
    if (snapshot.status == NERStatus::NOT_LOADED && !(TextInterruptScope::Context() ? CallerSettings()->autoDownload : auto_download_.load())) {
        const auto *metadata = GetModelMetadata(current_model_name_);
        if (metadata) {
            const auto model_dir = TextModelDir(*metadata);
            if (!model_dir.empty() && !TextModelAssetsOnDisk(*metadata, model_dir)) {
                snapshot.status = NERStatus::NOT_DOWNLOADED;
                snapshot.message = NotDownloadedMessage(*metadata, model_dir);
            }
        }
    }
#endif
    return snapshot;
}

std::string NERModelManager::DefaultModelPath() const {
    const auto *metadata = GetModelMetadata(current_model_name_);
    if (!metadata) {
        return "";
    }
    auto model_dir = TextModelDir(*metadata);
    if (model_dir.empty()) {
        return "";
    }
    return (model_dir / metadata->files[0].name).string();
}

std::string NERModelManager::GetModelPath() const {
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (!model_path_.empty()) {
            return model_path_;
        }
    }
    return DefaultModelPath();
}

double NERModelManager::GetModelSizeMB() const {
    std::string path = GetModelPath();
    if (path.empty()) return 0.0;

    try {
        if (std::filesystem::exists(path)) {
            auto size = std::filesystem::file_size(path);
            return static_cast<double>(size) / (1024.0 * 1024.0);
        }
    } catch (...) {
        // Ignore errors
    }
    return 0.0;
}

void NERModelManager::EnsureInitialized() {
#if HAVE_NER_GGML
    // Check if already initialized
    if (status_.load() == NERStatus::LOADED) {
        return;
    }

    std::lock_guard<std::mutex> lock(init_lock_);

    // Double-check after acquiring lock: another thread may have loaded the
    // model, or failed / skipped the download, while this one waited
    if (status_.load() == NERStatus::LOADED || status_.load() == NERStatus::NOT_AVAILABLE) {
        return;
    }

    std::shared_ptr<std::atomic<bool>> attempted;
    if (auto context = TextInterruptScope::Context()) {
        attempted = StatementSettings<std::shared_ptr<std::atomic<bool>>>(context,
            "anofox.text.ner.attempt." + current_model_name_, [] { return std::make_shared<std::atomic<bool>>(false); });
        if (attempted->exchange(true)) return;
    }
    try { LoadModel(); }
    catch (...) {
        // DuckDB may retry a constant expression after declining to fold it.
        // A permission/cancellation exception must never turn that retry into
        // a silent NOT_LOADED dictionary fallback.
        if (attempted) attempted->store(false);
        throw;
    }
#else
    status_.store(NERStatus::NOT_AVAILABLE);
    SetStatusMessage("ggml not compiled in");
#endif
}

void NERModelManager::LoadModel() {
    const auto model_name = current_model_name_;
    const auto *metadata = GetModelMetadata(model_name);
    const auto model_dir = TextModelDir(*metadata);
    const auto device = GetDevice();
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        current_model_name_ = model_name;
        device_name_ = device;
        selection_revision_ = CallerSettings()->selectionRevision;
        model_path_ = (model_dir / metadata->files[0].name).string();
    }
    try {
        if (device != "AUTO" && device != "CPU") {
            throw std::runtime_error("ggml backend: device '" + device + "' is not supported; use AUTO or CPU");
        }
        const auto refusal = ::anofox::ggml_adapter::UnsupportedCpuReason();
        if (!refusal.empty()) throw std::runtime_error(refusal);
        if (model_dir.empty()) throw std::runtime_error("Cannot determine NER model directory (HOME/USERPROFILE not set)");
        if (!TextModelAssetsOnDisk(*metadata, model_dir) && !(TextInterruptScope::Context() ? CallerSettings()->autoDownload : auto_download_.load())) {
            SetStatusMessage(NotDownloadedMessage(*metadata, model_dir));
            status_.store(NERStatus::NOT_DOWNLOADED);
            return;
        }
        auto entry = LoadedEntry(*metadata);
        auto loadGuard = LockInterruptibly(entry->mutex);
        labels_ = metadata->labels;
        use_token_type_ids_ = metadata->uses_token_type_ids;
        if (entry->model) {
            model_ = entry->model;
            tokenizer_ = entry->tokenizer;
            max_batch_size_ = entry->maxBatch;
            SetStatusMessage("Model loaded successfully (" + model_name + ", device: CPU)");
            status_.store(NERStatus::LOADED);
            return;
        }
        const bool allowDownload = TextInterruptScope::Context() ? CallerSettings()->autoDownload : auto_download_.load();
        if (!allowDownload) {
            for (const auto &file : metadata->files) {
                const auto error = VerifyArtifact((model_dir / file.name).string(), file);
                if (!error.empty()) throw std::runtime_error(error + "; use text_download_model('" + model_name + "') to repair");
            }
        }
        status_.store(NERStatus::DOWNLOADING);
        if (allowDownload && !DownloadModel(*metadata, model_dir.string())) {
            status_.store(NERStatus::FAILED);
            return;
        }
        tokenizer_ = std::make_shared<WordPieceTokenizer>();
        if (!tokenizer_->Load((model_dir / "vocab.txt").string())) throw std::runtime_error("Cannot load NER vocab.txt");
        labels_ = metadata->labels; // generated from the hash-verified config.json
        use_token_type_ids_ = metadata->uses_token_type_ids;
        max_batch_size_ = entry->maxBatch;
        model_ = std::make_shared<NERGgmlModel>(model_name, (model_dir / metadata->files[0].name).string(),
            [counter = entry->maxBatch](size_t batch) {
                auto previous = counter->load(std::memory_order_relaxed);
                while (previous < batch && !counter->compare_exchange_weak(previous, batch, std::memory_order_relaxed)) {}
            });
        auto error = ProbeInference();
        if (!error.empty()) throw std::runtime_error(error);
        entry->model = model_;
        entry->tokenizer = tokenizer_;
        SetStatusMessage("Model loaded successfully (" + model_name + ", device: CPU)");
        status_.store(NERStatus::LOADED);
        AnofoxTrace(AnofoxLogLevel::Info, "ner: Loaded ggml model " + model_name);
    } catch (const PermissionException &) {
        model_.reset();
        status_.store(NERStatus::NOT_LOADED);
        throw PermissionException(
            "NER model '" + model_name + "' is not cached and cannot be downloaded because "
            "enable_external_access is false. SET anofox_tab_text_auto_download = false to run "
            "pattern-based detection only, or provision the model via text_download_model('" +
            model_name + "').");
    } catch (const InterruptException &) {
        model_.reset();
        status_.store(NERStatus::NOT_LOADED);
        throw;
    } catch (const std::exception &e) {
        model_.reset();
        SetStatusMessage(e.what());
        status_.store(NERStatus::FAILED);
        AnofoxTrace(AnofoxLogLevel::Error, "ner: Failed to load model: " + std::string(e.what()));
    }
}

bool NERModelManager::DownloadModel(const ModelMetadata &metadata, const std::string &directory) {
    std::string base;
    if (TextInterruptScope::Context()) base = CallerSettings()->base;
    else { std::lock_guard<std::mutex> lock(state_mutex_); base = model_base_url_; }
    const auto error = DownloadTextModel(metadata, directory, base, [this](const std::string &file) {
        status_.store(NERStatus::DOWNLOADING);
        SetStatusMessage("Downloading " + file);
    });
    if (!error.empty()) SetStatusMessage(error);
    return error.empty();
}

std::string NERModelManager::ProbeInference() {
#if HAVE_NER_GGML
    // Probe two dynamic sequence lengths before publishing LOADED.
    static const std::vector<std::string> probes = {
        "Sabine Weiß lives in Berlin.",
        "Sabine Weiß from Allianz called about the claim of Jürgen Schäfer in München; please call her back "
        "before Friday, the documents are complete."};
    try {
        for (const auto &probe : probes) {
            InferSequence(tokenizer_->Encode(probe), probe);
        }
    } catch (const InterruptException &) {
        throw;
    } catch (const std::exception &e) {
        std::string message = e.what();
        // Backend messages can span several lines; keep the trace line on one
        std::replace(message.begin(), message.end(), '\n', ' ');
        return message;
    }
#endif
    return "";
}


namespace {
thread_local const NERResultScope *ner_result_scope = nullptr;
}

NERResultScope::NERResultScope(const std::string &text, const std::vector<NEREntity> &entities)
    : text_(text), entities_(entities), previous_(ner_result_scope) {
    ner_result_scope = this;
}

NERResultScope::~NERResultScope() {
    ner_result_scope = previous_;
}

const std::vector<NEREntity> *NERResultScope::Lookup(const std::string &text) {
    for (auto scope = ner_result_scope; scope; scope = scope->previous_) {
        if (scope->text_ == text) return &scope->entities_;
    }
    return nullptr;
}

void NERModelManager::RecordBatchSize(size_t batch) {
    auto previous = max_batch_size_->load(std::memory_order_relaxed);
    while (previous < batch && !max_batch_size_->compare_exchange_weak(previous, batch, std::memory_order_relaxed)) {
    }
}

std::vector<NEREntity> NERModelManager::RunSingleInference(const std::string &text, bool required) {
#if HAVE_NER_GGML
    // Check cache first. Get/Put are fully synchronized internally and Put is
    // a safe no-op when the capacity is 0, so no unsynchronized
    // Capacity() pre-check is needed (issue #50)
    // Looked up once: every lookup reads the statement settings under a lock
    auto *cache = ResultCache();
    if (cache) {
        auto cached = cache->Get(text);
        if (cached) {
            AnofoxTrace(AnofoxLogLevel::Debug, "ner: Cache hit");
            return *cached;
        }
    }

    // Before the (slow) inference, outside the try below, which turns errors into "no entities"
    NERInterruptScope::Check();

    // tokenizer_ and model_ are immutable once status_ is
    // LOADED (checked by the callers), so reading them here is safe
    if (!tokenizer_ || !tokenizer_->IsLoaded()) {
        AnofoxTrace(AnofoxLogLevel::Error, "ner: Tokenizer not loaded");
        if (required) {
            throw InvalidInputException("anofox_ner_required is true but NER inference failed: tokenizer not loaded");
        }
        return {};
    }

    try {
        // Tokenize input; ids and offsets are returned by value so no
        // tokenizer state is shared between concurrent calls (issue #50)
        TokenizedInput tokenized = tokenizer_->Encode(text);
        if (tokenized.ids.size() < 2) {
            // Every encoded text has at least the two special tokens
            if (required) {
                throw std::runtime_error("the tokenizer returned no tokens");
            }
            return {};
        }

        // Longer inputs run as overlapping windows: the model accepts at
        // most max_seq_length_ tokens (issue #56) and misses entities at late
        // positions well before that (see NER_WINDOW_TOKENS)
        const size_t window_tokens = (std::min)(NER_WINDOW_TOKENS, max_seq_length_);
        std::vector<NEREntity> entities;
        if (tokenized.ids.size() <= window_tokens) {
            entities = InferSequence(std::move(tokenized), text);
        } else {
            // The windows keep the original byte offsets, so their entities
            // map straight back to the text; each window reports the
            // entities that start in its own part of the overlap
            const size_t content_tokens = tokenized.ids.size() - 2;
            const auto windows = PlanNERWindows(content_tokens, window_tokens - 2, NER_WINDOW_OVERLAP);
            AnofoxTrace(AnofoxLogLevel::Debug,
                        "ner: input of " + std::to_string(tokenized.ids.size()) + " tokens split into " +
                            std::to_string(windows.size()) + " windows of up to " +
                            std::to_string(window_tokens) + " tokens");
            std::vector<NEREntity> collected;
            for (const auto &window : windows) {
                const size_t own_begin = tokenized.offsets[window.own_begin + 1].first;
                const size_t own_end = window.own_end >= content_tokens
                                           ? std::string::npos
                                           : tokenized.offsets[window.own_end + 1].first;
                for (auto &entity : InferSequence(SliceTokenizedWindow(tokenized, window), text)) {
                    if (entity.start_pos >= own_begin && entity.start_pos < own_end) {
                        collected.push_back(std::move(entity));
                    }
                }
            }
            entities = CombineWindowEntities(std::move(collected), text);
        }

        // Store in cache (no-op when the cache is disabled)
        if (cache) {
            cache->Put(text, entities);
        }

        return entities;

    } catch (const InterruptException &) {
        throw;
    } catch (const std::exception &e) {
        AnofoxTrace(AnofoxLogLevel::Error, "ner: Inference error: " + std::string(e.what()));
        if (required) {
            throw InvalidInputException("anofox_ner_required is true but NER inference failed: %s", e.what());
        }
        return {};
    }
#else
    if (required) {
        throw InvalidInputException("anofox_ner_required is true but NER support is not available in this build");
    }
    return {};
#endif
}

std::vector<NEREntity> NERModelManager::InferSequence(TokenizedInput tokenized, const std::string &text) {
    if (!model_ || tokenized.ids.size() < 2 || tokenized.ids.size() > NER_WINDOW_TOKENS) {
        throw std::runtime_error("Invalid NER inference sequence");
    }
    auto logits = model_->Run(tokenized.ids, use_token_type_ids_, labels_.size());
    return PostProcess(logits, tokenized.ids.size(), text, tokenized.offsets);
}

std::vector<NEREntity> NERModelManager::ExtractEntities(const std::string &text, bool required) {
    if (const auto result = NERResultScope::Lookup(text)) return *result;
    // A value without any word (hex digests, ids, numbers) holds nothing the
    // model could tag; skipping it saves a full inference per value
    if (!HasNaturalLanguageWord(text)) {
        return {};
    }
    if (!IsAvailable()) {
        if (!required) return {};
        RequireAvailable();
    }
    return RunSingleInference(text, required);
}

std::vector<NEREntity> NERModelManager::PostProcess(
    const std::vector<float> &logits,
    size_t seq_length,
    const std::string &text,
    const std::vector<std::pair<size_t, size_t>> &offsets
) {
    std::vector<NEREntity> entities;
    const auto &labels = labels_;
    const size_t num_labels = labels.size();

    // Skip [CLS] and [SEP] tokens
    size_t start_idx = 1;
    size_t end_idx = seq_length - 1;

    std::string current_entity;
    std::string current_label;
    size_t entity_start = 0;
    size_t entity_end = 0;
    double entity_confidence = 0.0;
    int entity_token_count = 0;

    for (size_t i = start_idx; i < end_idx && i < offsets.size(); ++i) {
        // Get logits for this position
        const float* pos_logits = &logits[i * num_labels];

        // Apply softmax and find max
        float max_logit = *std::max_element(pos_logits, pos_logits + num_labels);
        float sum_exp = 0.0f;
        for (size_t j = 0; j < num_labels; ++j) {
            sum_exp += std::exp(pos_logits[j] - max_logit);
        }

        size_t best_label_idx = 0;
        float best_prob = 0.0f;
        for (size_t j = 0; j < num_labels; ++j) {
            float prob = std::exp(pos_logits[j] - max_logit) / sum_exp;
            if (prob > best_prob) {
                best_prob = prob;
                best_label_idx = j;
            }
        }

        const std::string &label = labels[best_label_idx];

        // Check if this is a B- (begin) or I- (inside) tag; a tag of a type
        // that is not reported (DATE) is read as O
        bool is_begin = label.size() > 2 && label[0] == 'B' && label[1] == '-';
        bool is_inside = label.size() > 2 && label[0] == 'I' && label[1] == '-';
        std::string entity_type = (is_begin || is_inside) ? label.substr(2) : "";
        if (!entity_type.empty() && !IsReportedNEREntityType(entity_type)) {
            is_begin = false;
            is_inside = false;
            entity_type.clear();
        }

        if (is_begin) {
            // Save previous entity if exists
            if (!current_entity.empty() && entity_token_count > 0) {
                entities.emplace_back(
                    current_entity,
                    current_label,
                    entity_start,
                    entity_end,
                    entity_confidence / entity_token_count
                );
            }

            // Start new entity
            current_entity = text.substr(offsets[i].first, offsets[i].second - offsets[i].first);
            current_label = entity_type;
            entity_start = offsets[i].first;
            entity_end = offsets[i].second;
            entity_confidence = best_prob;
            entity_token_count = 1;

        } else if (is_inside && entity_type == current_label) {
            // Continue current entity
            size_t token_start = offsets[i].first;
            size_t token_end = offsets[i].second;

            // Add space if there's a gap
            if (token_start > entity_end) {
                current_entity += text.substr(entity_end, token_start - entity_end);
            }
            current_entity += text.substr(token_start, token_end - token_start);
            entity_end = token_end;
            entity_confidence += best_prob;
            entity_token_count++;

        } else {
            // End current entity
            if (!current_entity.empty() && entity_token_count > 0) {
                entities.emplace_back(
                    current_entity,
                    current_label,
                    entity_start,
                    entity_end,
                    entity_confidence / entity_token_count
                );
            }
            current_entity.clear();
            current_label.clear();
            entity_token_count = 0;
        }
    }

    // Save final entity if exists
    if (!current_entity.empty() && entity_token_count > 0) {
        entities.emplace_back(
            current_entity,
            current_label,
            entity_start,
            entity_end,
            entity_confidence / entity_token_count
        );
    }

    // Merge consecutive entities of same type to fix model fragmentation
    // Example: ["Don", "au", "wo", "ert", "h"] all tagged as LOCATION
    // -> merge to single entity "Donauwoerth"
    return MergeConsecutiveSameTypeEntities(entities);
}

// ============================================================================
// Cache Management Methods
// ============================================================================

LRUCache<std::string, std::vector<NEREntity>> *NERModelManager::ResultCache() const {
    auto context = TextInterruptScope::Context();
    if (!context) return result_cache_.get();
    const auto capacity = CallerSettings()->cacheSize;
    if (result_cache_->Capacity() != capacity) result_cache_->SetCapacity(capacity);
    return result_cache_.get();
}

bool NERModelManager::IsRequired() const {
    return TextInterruptScope::Context() ? CallerSettings()->required : required_.load();
}

size_t NERModelManager::GetCacheSize() const {
    if (auto *cache = ResultCache()) {
        return cache->Size();
    }
    return 0;
}

size_t NERModelManager::GetCacheCapacity() const {
    if (auto *cache = ResultCache()) {
        return cache->Capacity();
    }
    return 0;
}

void NERModelManager::SetCacheCapacity(size_t capacity) {
    if (result_cache_) {
        result_cache_->SetCapacity(capacity);
        AnofoxTrace(AnofoxLogLevel::Info,
            "ner: Cache capacity set to " + std::to_string(capacity));
    }
}

void NERModelManager::ClearCache() {
    if (auto *cache = ResultCache()) {
        cache->Clear();
        AnofoxTrace(AnofoxLogLevel::Debug, "ner: Cache cleared");
    }
}

void NERModelManager::SetDevice(const std::string &device_name) {
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        device_name_ = device_name;
    }
    if (status_.load() == NERStatus::LOADED) {
        AnofoxTrace(AnofoxLogLevel::Info, "ner: Device set to '" + device_name +
                                              "'; the model is already loaded, so it takes effect in a new process");
        return;
    }
    AnofoxTrace(AnofoxLogLevel::Info, "ner: Device set to '" + device_name + "' (takes effect at the next model load)");
    RequestReload("anofox_ner_device changed");
}

namespace {

// A legacy device setting without a virtual-device prefix: CPU, or GPU / NPU with
// an optional ".<index>" (GPU.0, NPU.1)
bool IsPhysicalDeviceName(const std::string &name) {
    if (name == "CPU" || name == "GPU" || name == "NPU") {
        return true;
    }
    if ((name.rfind("GPU.", 0) == 0 || name.rfind("NPU.", 0) == 0) && name.size() > 4) {
        return std::all_of(name.begin() + 4, name.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
    }
    return false;
}

const char *NERStatusName(NERStatus status) {
    switch (status) {
        case NERStatus::NOT_LOADED: return "NOT_LOADED";
        case NERStatus::DOWNLOADING: return "DOWNLOADING";
        case NERStatus::LOADED: return "LOADED";
        case NERStatus::FAILED: return "FAILED";
        case NERStatus::NOT_AVAILABLE: return "NOT_AVAILABLE";
        case NERStatus::NOT_DOWNLOADED: return "NOT_DOWNLOADED";
    }
    return "UNKNOWN";
}

} // anonymous namespace

std::string NERModelManager::ValidateDeviceSetting(const std::string &device_name) {
    // The public device API spells devices in upper case; spaces around list items are dropped
    std::string normalized;
    for (unsigned char c : device_name) {
        if (!std::isspace(c)) {
            normalized += static_cast<char>(std::toupper(c));
        }
    }

    bool valid = normalized == "AUTO" || IsPhysicalDeviceName(normalized);
    const auto colon = normalized.find(':');
    if (!valid && colon != std::string::npos) {
        // Virtual devices over a list of physical devices: AUTO:GPU,CPU,
        // HETERO:GPU,CPU, MULTI:GPU.1,CPU
        const std::string prefix = normalized.substr(0, colon);
        if (prefix == "AUTO" || prefix == "HETERO" || prefix == "MULTI") {
            const std::string list = normalized.substr(colon + 1);
            valid = !list.empty();
            size_t start = 0;
            while (valid && start <= list.size()) {
                const size_t comma = (std::min)(list.find(',', start), list.size());
                valid = IsPhysicalDeviceName(list.substr(start, comma - start));
                start = comma + 1;
            }
        }
    }
    if (!valid) {
        throw InvalidInputException("Unsupported anofox_ner_device '" + device_name +
                                    "'. Use AUTO, CPU, GPU, NPU, an indexed device such as GPU.0, or AUTO:, HETERO: "
                                    "or MULTI: followed by a comma-separated device list (HETERO:GPU,CPU)");
    }
    return normalized;
}

bool NERModelManager::RequestReload(const std::string &reason) {
    // Only a load that ended without a model is retried; LOADED (immutable
    // model) and DOWNLOADING (a load in progress) are left alone
    for (auto from : {NERStatus::FAILED, NERStatus::NOT_DOWNLOADED}) {
        auto expected = from;
        if (status_.compare_exchange_strong(expected, NERStatus::NOT_LOADED)) {
            SetStatusMessage(std::string("Model not loaded yet: ") + reason + " after status " + NERStatusName(from) +
                             "; the next detection loads it again");
            AnofoxTrace(AnofoxLogLevel::Info, std::string("ner: ") + reason + ", status " + NERStatusName(from) +
                                                  " cleared; the next detection loads the model again");
            return true;
        }
    }
    return false;
}

void NERModelManager::RequireModel() {
    if (status_.load() == NERStatus::LOADED) {
        return;
    }
    // Loads the model, or waits for a load in progress in another thread
    EnsureInitialized();
    const auto snapshot = GetStatusSnapshot();
    std::string hint;
    switch (snapshot.status) {
        case NERStatus::NOT_DOWNLOADED:
            // The status message already says how to get the model
            break;
        case NERStatus::FAILED:
            hint = " Fix the cause shown by anofox_ner_status(): SET anofox_ner_device or anofox_tab_text_ner_model makes the "
                   "next detection load the model again (e.g. SET anofox_ner_device = 'CPU').";
            break;
        case NERStatus::NOT_AVAILABLE:
            hint = " This build has no NER support (ggml is not included).";
            break;
        default:
            return;  // LOADED
    }
    std::string message = snapshot.message;
    while (!message.empty() && std::isspace(static_cast<unsigned char>(message.back()))) {
        message.pop_back();
    }
    AnofoxTrace(AnofoxLogLevel::Warn, std::string("ner: anofox_ner_required is true but the model is ") +
                                          NERStatusName(snapshot.status));
    throw InvalidInputException(std::string("anofox_ner_required is true but the NER model is not available (status ") +
                                NERStatusName(snapshot.status) + ": " + message + ")." + hint +
                                " Or SET anofox_ner_required = false to fall back to the name dictionary for NAME "
                                "(ORGANIZATION, LOCATION and MISC are then not detected), or restrict "
                                "anofox_pii_enabled_types to types that need no NER model.");
}

void NERModelManager::RequireAvailable() {
    RequireModel();
    if (!IsAvailable()) {
        throw InvalidInputException("anofox_ner_required is true but the NER model is not available (status %s)",
                                    NERStatusName(GetStatus()));
    }
}

void NERModelManager::SetAutoDownload(bool enabled) {
    auto_download_.store(enabled);
    if (enabled) {
        // Let the next NER call retry the download it skipped
        auto expected = NERStatus::NOT_DOWNLOADED;
        status_.compare_exchange_strong(expected, NERStatus::NOT_LOADED);
    }
    AnofoxTrace(AnofoxLogLevel::Info,
                std::string("ner: Auto download ") + (enabled ? "enabled" : "disabled"));
}

std::string NERModelManager::GetDevice() const {
    if (TextInterruptScope::Context()) return CallerSettings()->device;
    std::lock_guard<std::mutex> lock(state_mutex_);
    return device_name_;
}

void NERModelManager::SetModelBaseUrl(const std::string &base) {
    { std::lock_guard<std::mutex> lock(state_mutex_); model_base_url_ = base; }
    RequestReload("anofox_tab_text_model_base_url changed");
}

// ============================================================================
// Batch Processing
// ============================================================================

std::vector<std::vector<NEREntity>> NERModelManager::ExtractEntitiesBatch(
    const std::vector<std::string> &texts,
    bool required
) {
    std::vector<std::vector<NEREntity>> all_results(texts.size());
    if (texts.empty()) {
        return all_results;
    }
    if (!IsAvailable()) {
        if (!required) return all_results;
        RequireAvailable();
    }

#if HAVE_NER_GGML
    if (!tokenizer_ || !tokenizer_->IsLoaded()) {
        AnofoxTrace(AnofoxLogLevel::Error, "ner: Tokenizer not loaded");
        if (required) {
            throw InvalidInputException("anofox_ner_required is true but NER inference failed: tokenizer not loaded");
        }
        return all_results;
    }

    // Looked up once per batch: every lookup reads the statement settings under a lock
    auto *cache = ResultCache();

    // Keep only bounded window queues, not all tokenized documents. The keys
    // reference the caller-owned input strings, which remain stable for this call.
    std::unordered_map<std::string_view, size_t> unique;
    std::vector<size_t> owners(texts.size());
    std::vector<bool> windowed(texts.size(), false), failed(texts.size(), false), cached(texts.size(), false);
    struct WindowJob {
        size_t owner;
        TokenizedInput input;
        size_t ownBegin;
        size_t ownEnd;
    };
    constexpr std::array<size_t, 6> BUCKET_TOKENS = {8, 16, 32, 64, 128, 256};
    constexpr size_t MAX_BATCH = 32;
    constexpr size_t MAX_TOKEN_SLOTS = 1024;
    std::array<std::vector<WindowJob>, BUCKET_TOKENS.size()> pending;

    auto flush = [&](size_t bucket) {
        auto &jobs = pending[bucket];
        if (jobs.empty()) return;
        NERInterruptScope::Check();
        const size_t tokens = BUCKET_TOKENS[bucket];
        std::vector<int64_t> ids(jobs.size() * tokens, tokenizer_->PaddingTokenId());
        std::vector<size_t> lengths;
        for (size_t row = 0; row < jobs.size(); ++row) {
            lengths.push_back(jobs[row].input.ids.size());
            std::copy(jobs[row].input.ids.begin(), jobs[row].input.ids.end(), ids.begin() + row * tokens);
        }
        try {
            const auto logits = model_->RunBatch(ids, lengths, tokens, use_token_type_ids_, labels_.size());
            AnofoxTrace(AnofoxLogLevel::Debug, "ner: ggml batch B=" + std::to_string(jobs.size()) +
                                               " T=" + std::to_string(tokens));
            for (size_t row = 0; row < jobs.size(); ++row) {
                const auto &job = jobs[row];
                const auto begin = logits.begin() + row * tokens * labels_.size();
                const std::vector<float> unpadded(begin, begin + lengths[row] * labels_.size());
                for (auto &entity : PostProcess(unpadded, lengths[row], texts[job.owner], job.input.offsets)) {
                    if (!windowed[job.owner] || (entity.start_pos >= job.ownBegin && entity.start_pos < job.ownEnd)) {
                        all_results[job.owner].push_back(std::move(entity));
                    }
                }
            }
        } catch (const InterruptException &) {
            throw;
        } catch (const std::exception &error) {
            // Preserve the existing per-text failure/fallback behavior without
            // losing healthy neighbours if a batch cannot execute. Retry each
            // affected text once through the original scalar path below.
            AnofoxTrace(AnofoxLogLevel::Warn, "ner: batch inference failed; retrying texts: " + std::string(error.what()));
            for (const auto &job : jobs) failed[job.owner] = true;
        }
        jobs.clear();
    };

    for (size_t i = 0; i < texts.size(); ++i) {
        NERInterruptScope::Check();
        auto inserted = unique.emplace(texts[i], i);
        owners[i] = inserted.first->second;
        if (!inserted.second || !HasNaturalLanguageWord(texts[i])) continue;
        if (cache) {
            auto hit = cache->Get(texts[i]);
            if (hit) {
                all_results[i] = std::move(*hit);
                cached[i] = true;
                continue;
            }
        }
        const auto full = tokenizer_->Encode(texts[i]);
        if (full.ids.size() < 2) {
            failed[i] = required;  // the scalar path below reports the error
            continue;
        }
        const auto windows = PlanNERWindows(full.ids.size() - 2, NER_WINDOW_TOKENS - 2, NER_WINDOW_OVERLAP);
        windowed[i] = windows.size() > 1;
        for (const auto &window : windows) {
            auto input = windowed[i] ? SliceTokenizedWindow(full, window) : full;
            const size_t bucket = std::lower_bound(BUCKET_TOKENS.begin(), BUCKET_TOKENS.end(), input.ids.size()) -
                                  BUCKET_TOKENS.begin();
            const auto ownBegin = full.offsets[window.own_begin + 1].first;
            const auto ownEnd = window.own_end >= full.ids.size() - 2 ? std::string::npos
                                                                   : full.offsets[window.own_end + 1].first;
            pending[bucket].push_back({i, std::move(input), ownBegin, ownEnd});
            if (pending[bucket].size() == (std::min)(MAX_BATCH, MAX_TOKEN_SLOTS / BUCKET_TOKENS[bucket])) flush(bucket);
        }
    }
    for (size_t bucket = 0; bucket < pending.size(); ++bucket) flush(bucket);
    for (size_t i = 0; i < texts.size(); ++i) {
        if (owners[i] != i || cached[i]) continue;
        if (failed[i]) {
            all_results[i] = RunSingleInference(texts[i], required);
        } else {
            if (windowed[i]) all_results[i] = CombineWindowEntities(std::move(all_results[i]), texts[i]);
            if (cache) cache->Put(texts[i], all_results[i]);
        }
    }
    for (size_t i = 0; i < texts.size(); ++i) {
        if (owners[i] != i) all_results[i] = all_results[owners[i]];
    }

#endif

    return all_results;
}

// ============================================================================
// Configuration Options
// ============================================================================

namespace {

void ValidateTextValue(Value &parameter, const std::string &name, const std::string &kind) {
    if (parameter.IsNull()) throw InvalidInputException(name + " cannot be NULL");
    if (kind == "cache" && BigIntValue::Get(parameter) < 0) throw InvalidInputException(name + " cannot be negative");
    if (kind == "model" && !GetModelMetadata(StringValue::Get(parameter)))
        throw InvalidInputException(name + ": unsupported NER model '" + StringValue::Get(parameter) +
                                    "'. Available models: " + GetValidModelNames());
    if (kind == "base" && !StringValue::Get(parameter).empty() && !IsTextModelURL(StringValue::Get(parameter)))
        throw InvalidInputException(name + " must use https:// or file:// with an empty host or localhost; UNC paths are not allowed (empty selects the pinned model family)");
}
#define TEXT_SETTERS(SUFFIX, CANONICAL, ALIAS, KIND) \
void SetText##SUFFIX##Option(ClientContext &context, SetScope scope, Value &parameter) { \
    ValidateTextValue(parameter, CANONICAL, KIND); SyncTextSetting(context, scope, parameter, ALIAS); \
    if (std::string(KIND) == "model") NoteSelectionSet(context); \
} \
void SetDeprecatedNER##SUFFIX##Option(ClientContext &context, SetScope scope, Value &parameter) { \
    WarnDeprecatedTextSetting(context, ALIAS, CANONICAL); \
    ValidateTextValue(parameter, ALIAS, KIND); SyncTextSetting(context, scope, parameter, CANONICAL); \
    if (std::string(KIND) == "model") NoteSelectionSet(context); \
}
TEXT_SETTERS(CacheSize, "anofox_tab_text_cache_size", "anofox_ner_cache_size", "cache")
TEXT_SETTERS(Model, "anofox_tab_text_ner_model", "anofox_ner_model", "model")
TEXT_SETTERS(AutoDownload, "anofox_tab_text_auto_download", "anofox_ner_auto_download", "bool")
TEXT_SETTERS(ModelBaseUrl, "anofox_tab_text_model_base_url", "anofox_ner_model_base_url", "base")
#undef TEXT_SETTERS

void SetNERDeviceOption(ClientContext &context, SetScope, Value &parameter) {
    if (parameter.IsNull()) throw InvalidInputException("anofox_ner_device cannot be NULL");
    parameter = Value(NERModelManager::ValidateDeviceSetting(StringValue::Get(parameter)));
    NoteSelectionSet(context);
}
void SetNERRequiredOption(ClientContext &, SetScope, Value &parameter) {
    if (parameter.IsNull()) throw InvalidInputException("anofox_ner_required cannot be NULL");
}

} // anonymous namespace

void RegisterNEROptions(ExtensionLoader &loader) {
    auto &config = DBConfig::GetConfig(loader.GetDatabaseInstance());

    RegisterTextAliasPair(config, "anofox_tab_text_model_base_url", "anofox_ner_model_base_url",
        "Download base for all text models (https:// or file://); empty uses the pinned model family", LogicalTypeId::VARCHAR,
        Value(""), SetTextModelBaseUrlOption, SetDeprecatedNERModelBaseUrlOption);
    RegisterTextAliasPair(config, "anofox_tab_text_cache_size", "anofox_ner_cache_size",
        "LRU entries per caller and text task (0 disables)", LogicalTypeId::BIGINT,
        Value::BIGINT(static_cast<int64_t>(NERModelManager::DEFAULT_CACHE_SIZE)),
        SetTextCacheSizeOption, SetDeprecatedNERCacheSizeOption);
    RegisterTextAliasPair(config, "anofox_tab_text_ner_model", "anofox_ner_model",
        "NER model to use: " + DescribeSupportedModels() + "; resolved from the caller",
        LogicalTypeId::VARCHAR, Value(NER_DEFAULT_MODEL), SetTextModelOption, SetDeprecatedNERModelOption);
    RegisterTextAliasPair(config, "anofox_tab_text_auto_download", "anofox_ner_auto_download",
        "Download missing text models on first use; explicit text_download_model works when false. "
        "NER retains its optional dictionary fallback unless anofox_ner_required is true.",
        LogicalTypeId::BOOLEAN, Value::BOOLEAN(true), SetTextAutoDownloadOption, SetDeprecatedNERAutoDownloadOption);
    // Model selection is owned by the task lanes; NULL means no model selected.
    for (const auto task : {"match"}) {
        const auto name = duckdb_compat::IdentifierType(std::string("anofox_tab_text_") + task + "_model");
        config.AddExtensionOption(name,
            std::string("Default text ") + task + " model (NULL until the task model is selected)",
            LogicalTypeId::VARCHAR, Value(LogicalTypeId::VARCHAR));
        // DuckDB treats a NULL extension default as absent. Seed an explicit
        // NULL until the task lane supplies its selected model's default.
        Value existing;
        if (!config.TryGetCurrentSetting(name, existing)) {
            config.SetOptionByName(name, Value(LogicalTypeId::VARCHAR));
        }
    }

    config.AddExtensionOption("anofox_ner_device",
                              "NER device setting: AUTO (default) and CPU run on ggml CPU; GPU, NPU, an indexed device "
                              "(GPU.0) or AUTO:/HETERO:/MULTI: lists remain accepted but fail at model load; takes effect at "
                              "the next model load, and setting it retries a load that failed",
                              LogicalTypeId::VARCHAR,
                              Value("AUTO"),
                              SetNERDeviceOption);

    config.AddExtensionOption("anofox_ner_required",
                              "Raise an error when PII detection needs the NER model (NAME, ORGANIZATION, LOCATION, "
                              "MISC) and it is not available (NOT_DOWNLOADED, FAILED, NOT_AVAILABLE) instead of "
                              "falling back to the name dictionary",
                              LogicalTypeId::BOOLEAN,
                              Value::BOOLEAN(false),
                              SetNERRequiredOption);
}

} // namespace anofox
} // namespace duckdb
