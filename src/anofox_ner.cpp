#include "anofox_ner.hpp"
#include "anofox_ner_ggml.hpp"
#include "anofox_ner_profile.hpp"
#include "anofox_ggml_adapter/cpu_support.hpp"
#include "anofox_ggml_adapter/devices.hpp"
#include <openssl/evp.h>
#include <iomanip>
#include <random>
#include "anofox_raii.hpp"
#include "anofox_curl_ca.hpp"
#include "anofox_trace.hpp"
#include "yyjson.hpp"
#include "duckdb.hpp"
#include "duckdb/parallel/task_scheduler.hpp"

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
#include <curl/curl.h>

#if HAVE_SENTENCEPIECE
#include <sentencepiece_processor.h>
#include <sentencepiece.pb.h>
#endif

using namespace duckdb_yyjson;

// Callback function for curl to write downloaded data to file
static size_t WriteDataToFile(void *ptr, size_t size, size_t nmemb, FILE *stream) {
    return fwrite(ptr, 1, size * nmemb, stream);
}

namespace duckdb {
namespace anofox {

// ============================================================================
// Model Metadata Registry
// ============================================================================

/**
 * Metadata for supported NER models.
 *
 * All on-disk asset paths and download URLs are derived from this registry
 * (one directory per model name), so a model may only be listed here if its
 * assets are actually downloadable (issue #56). The previously advertised
 * "xlm-roberta-multi" entry was removed: its HuggingFace URLs do not exist
 * (HTTP 401, the repository has no ONNX export) and SentencePiece support is
 * disabled in the build, so selecting it silently ran DistilBERT instead.
 */
struct NERArtifact {
    std::string name;
    std::string sha256;
    uint64_t size;
};
struct ModelMetadata {
    std::string name;
    std::string licence;
    std::vector<std::string> languages;
    // Retain the published approximate download budgets in the setting
    // description; exact v2 payload sizes live in files below.
    size_t model_size_mb;
    std::vector<std::string> labels;
    bool uses_token_type_ids;
    std::vector<NERArtifact> files;
};
#include "anofox_ner_registry.inc"
static constexpr const char *NER_FORMAT_VERSION = "2";
// Pinned commit of datazoo/anofox-ner-models; the registry checks size and SHA-256 of every file.
static constexpr const char *NER_MODEL_BASE_URL =
    "https://huggingface.co/datazoo/anofox-ner-models/resolve/bb5d15af973cc2870c71599b4ef86c03543bb6af/";
static const std::vector<ModelMetadata> &GetSupportedModels() { return NER_MODELS; }

/**
 * Get metadata for a specific model by name
 * @return Pointer to metadata, or nullptr if not found
 */
static const ModelMetadata* GetModelMetadata(const std::string& model_name) {
    auto& models = GetSupportedModels();
    for (const auto& model : models) {
        if (model.name == model_name) {
            return &model;
        }
    }
    return nullptr;
}

/**
 * Get list of valid model names (for error messages)
 */
static std::string GetValidModelNames() {
    std::string result;
    auto& models = GetSupportedModels();
    for (size_t i = 0; i < models.size(); i++) {
        if (i > 0) result += ", ";
        result += models[i].name;
    }
    return result;
}

/**
 * One-line description of every model for the anofox_ner_model setting:
 * "distilbert-en (en, 66 MB, Apache-2.0), ..."
 */
static std::string DescribeSupportedModels() {
    std::string result;
    for (const auto &model : GetSupportedModels()) {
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

// Current model configuration (thread-safe singleton)
static std::string g_current_model_name = NER_DEFAULT_MODEL;
static std::mutex g_model_config_mutex;

static std::string GetCurrentModelName() {
    std::lock_guard<std::mutex> lock(g_model_config_mutex);
    return g_current_model_name;
}

static void SetCurrentModelName(const std::string& name) {
    std::lock_guard<std::mutex> lock(g_model_config_mutex);
    g_current_model_name = name;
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

NERModelManager::NERModelManager()
    : result_cache_(std::make_unique<LRUCache<std::string, std::vector<NEREntity>>>(DEFAULT_CACHE_SIZE)) {
    model_base_url_ = NER_MODEL_BASE_URL;
    const auto refusal = ::anofox::ggml_adapter::UnsupportedCpuReason();
    status_.store(refusal.empty() ? NERStatus::NOT_LOADED : NERStatus::NOT_AVAILABLE);
    status_message_ = refusal.empty() ? "ggml available, model not loaded" : refusal;
}

NERModelManager& NERModelManager::Instance() {
    static NERModelManager instance;
    return instance;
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

/**
 * Base directory for all NER model assets: ~/.duckdb/extensions/anofox/ner
 * Returns an empty path when no home directory can be determined.
 */
static std::filesystem::path NERModelBaseDir() {
#ifdef _WIN32
    // Windows: use USERPROFILE environment variable
    const char* userprofile = std::getenv("USERPROFILE");
    if (userprofile) {
        return std::filesystem::path(userprofile) / ".duckdb" / "extensions" / "anofox" / "ner";
    }
#else
    // Unix-like: use HOME environment variable
    const char* home = std::getenv("HOME");
    if (home) {
        return std::filesystem::path(home) / ".duckdb" / "extensions" / "anofox" / "ner";
    }
#endif
    return {};
}

/**
 * Per-model asset directory derived from the metadata registry:
 * <base>/<model name> (issue #56: one directory per model so tokenizer and
 * model assets always form a matched pair).
 */
static std::filesystem::path NERModelDir(const ModelMetadata &metadata) {
    auto base = NERModelBaseDir();
    if (base.empty()) {
        return {};
    }
    return base / metadata.name / NER_FORMAT_VERSION;
}

// Legacy ONNX/tokenizer.json directories are deliberately ignored, never migrated.
static bool ModelAssetsOnDisk(const ModelMetadata &metadata, const std::filesystem::path &model_dir) {
    for (const auto &file : metadata.files) {
        if (!std::filesystem::is_regular_file(model_dir / file.name)) return false;
    }
    return true;
}

static std::string NotDownloadedMessage(const ModelMetadata &metadata, const std::filesystem::path &model_dir) {
    return "NER model not downloaded: anofox_ner_auto_download is false. "
           "SET anofox_ner_auto_download = true to download it from Hugging Face, "
           "or place " + std::string("model.q8_0.safetensors, vocab.txt and config.json") + " in " + model_dir.string();
}

NERStatusSnapshot NERModelManager::GetStatusSnapshot() const {
    NERStatusSnapshot snapshot;
    snapshot.max_batch_size = max_batch_size_.load(std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        snapshot.status = status_.load();
        snapshot.message = status_message_;
        snapshot.model_path = model_path_;
        snapshot.model_name = current_model_name_;
        snapshot.device = device_name_;
    }
    if (snapshot.model_path.empty()) {
        snapshot.model_path = DefaultModelPath();
    }
#if HAVE_NER_GGML
    // Before the first detection the model is NOT_LOADED. When auto download
    // is off and the assets are not on disk, the first detection will not
    // load it either: report NOT_DOWNLOADED right away instead of after the
    // first (silently NER-less) query. The stored status is left alone so
    // placing the files on disk still lets the next detection load them.
    if (snapshot.status == NERStatus::NOT_LOADED && !auto_download_.load()) {
        const auto *metadata = GetModelMetadata(GetCurrentModelName());
        if (metadata) {
            const auto model_dir = NERModelDir(*metadata);
            if (!model_dir.empty() && !ModelAssetsOnDisk(*metadata, model_dir)) {
                snapshot.status = NERStatus::NOT_DOWNLOADED;
                snapshot.message = NotDownloadedMessage(*metadata, model_dir);
            }
        }
    }
#endif
    return snapshot;
}

std::string NERModelManager::DefaultModelPath() {
    const auto *metadata = GetModelMetadata(GetCurrentModelName());
    if (!metadata) {
        return "";
    }
    auto model_dir = NERModelDir(*metadata);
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
    if (status_.load() != NERStatus::NOT_LOADED) {
        return;
    }

    LoadModel();
#else
    status_.store(NERStatus::NOT_AVAILABLE);
    SetStatusMessage("ggml not compiled in");
#endif
}

void NERModelManager::LoadModel() {
    const auto model_name = GetCurrentModelName();
    const auto *metadata = GetModelMetadata(model_name);
    const auto model_dir = NERModelDir(*metadata);
    const auto device = GetDevice();
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        current_model_name_ = model_name;
        model_path_ = (model_dir / metadata->files[0].name).string();
    }
    try {
        if (device != "AUTO" && device != "CPU") {
            throw std::runtime_error("ggml backend: device '" + device + "' is not supported; use AUTO or CPU");
        }
        const auto refusal = ::anofox::ggml_adapter::UnsupportedCpuReason();
        if (!refusal.empty()) throw std::runtime_error(refusal);
        if (model_dir.empty()) throw std::runtime_error("Cannot determine NER model directory (HOME/USERPROFILE not set)");
        if (!ModelAssetsOnDisk(*metadata, model_dir) && !auto_download_.load()) {
            SetStatusMessage(NotDownloadedMessage(*metadata, model_dir));
            status_.store(NERStatus::NOT_DOWNLOADED);
            return;
        }
        status_.store(NERStatus::DOWNLOADING);
        if (!DownloadModel(*metadata, model_dir.string())) {
            status_.store(NERStatus::FAILED);
            return;
        }
        tokenizer_ = std::make_unique<WordPieceTokenizer>();
        if (!tokenizer_->Load((model_dir / "vocab.txt").string())) throw std::runtime_error("Cannot load NER vocab.txt");
        labels_ = metadata->labels; // generated from the hash-verified config.json
        use_token_type_ids_ = metadata->uses_token_type_ids;
        model_ = std::make_shared<NERGgmlModel>(model_name, (model_dir / metadata->files[0].name).string(),
                                              [this](size_t batch) { RecordBatchSize(batch); });
        auto error = ProbeInference();
        if (!error.empty()) throw std::runtime_error(error);
        SetStatusMessage("Model loaded successfully (" + model_name + ", device: CPU)");
        status_.store(NERStatus::LOADED);
        AnofoxTrace(AnofoxLogLevel::Info, "ner: Loaded ggml model " + model_name);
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

namespace {

// RAII wrappers for the C resources used during download (issue #56)
struct FileDeleter {
    void operator()(std::FILE *file) const noexcept {
        if (file) {
            fclose(file);
        }
    }
};
using FileHandle = std::unique_ptr<std::FILE, FileDeleter>;

struct CurlDeleter {
    void operator()(CURL *curl) const noexcept {
        if (curl) {
            curl_easy_cleanup(curl);
        }
    }
};
using CurlHandle = std::unique_ptr<CURL, CurlDeleter>;

// Hash in bounded chunks: verifying a model never allocates another weight buffer.
std::string VerifyArtifact(const std::string &path, const NERArtifact &artifact) {
    if (std::filesystem::file_size(path) != artifact.size) return "Size mismatch for " + artifact.name;
    std::ifstream file(path, std::ios::binary);
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> hash(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!file || !hash || EVP_DigestInit_ex(hash.get(), EVP_sha256(), nullptr) != 1) {
        return "Cannot verify " + artifact.name;
    }
    char buffer[65536];
    while (file.read(buffer, sizeof(buffer)) || file.gcount()) {
        NERInterruptScope::Check();
        if (EVP_DigestUpdate(hash.get(), buffer, static_cast<size_t>(file.gcount())) != 1) return "Cannot hash " + artifact.name;
    }
    if (file.bad()) return "Cannot read " + artifact.name;
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int length = 0;
    if (EVP_DigestFinal_ex(hash.get(), digest, &length) != 1) return "Cannot hash " + artifact.name;
    std::ostringstream hex;
    for (unsigned int i = 0; i < length; ++i) hex << std::hex << std::setw(2) << std::setfill('0') << unsigned(digest[i]);
    return hex.str() == artifact.sha256 ? "" : "SHA256 mismatch for " + artifact.name;
}

std::string DownloadToFileAtomic(const std::string &url, const std::string &dest, const NERArtifact &artifact) {
    const std::string tmp = dest + ".tmp." + std::to_string(std::random_device{}()) + "." +
                            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    struct Cleanup {
        std::string path;
        ~Cleanup() { std::error_code ec; std::filesystem::remove(path, ec); }
    } cleanup{tmp};
    {
        FileHandle file(fopen(tmp.c_str(), "wb"));
        CurlHandle curl(curl_easy_init());
        if (!file || !curl) return "Cannot start download of " + artifact.name;
        curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
        curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, WriteDataToFile);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, file.get());
        curl_easy_setopt(curl.get(), CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_CONNECTTIMEOUT, 30L);
        curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, 600L);
        curl_easy_setopt(curl.get(), CURLOPT_FAILONERROR, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_SSL_VERIFYHOST, 2L);
        ConfigureCurlCaBundle(curl.get(), "ner");
        const auto result = curl_easy_perform(curl.get());
        if (result != CURLE_OK) return artifact.name + ": " + curl_easy_strerror(result) + CurlCaErrorHint(result);
        if (fflush(file.get()) != 0 || ferror(file.get())) return "Cannot flush " + artifact.name;
    }
    auto error = VerifyArtifact(tmp, artifact);
    if (!error.empty()) return error;
    std::filesystem::rename(tmp, dest);
    return "";
}
} // anonymous namespace

bool NERModelManager::DownloadModel(const ModelMetadata &metadata, const std::string &directory) {
    std::string base;
    { std::lock_guard<std::mutex> lock(state_mutex_); base = model_base_url_; }
    if (base.empty() || base.back() != '/') base += '/';
    for (const auto &artifact : metadata.files) {
        const auto path = (std::filesystem::path(directory) / artifact.name).string();
        if (std::filesystem::exists(path)) {
            const auto error = VerifyArtifact(path, artifact);
            if (error.empty()) continue;
            std::filesystem::remove(path);
            SetStatusMessage(error);
            AnofoxTrace(AnofoxLogLevel::Error, "ner: " + error);
            return false;
        }
        std::filesystem::create_directories(directory);
        status_.store(NERStatus::DOWNLOADING);
        SetStatusMessage("Downloading " + artifact.name);
        AnofoxTrace(AnofoxLogLevel::Info, "ner: Downloading verified artifact " + metadata.name + "/" + artifact.name);
        const auto error = DownloadToFileAtomic(base + metadata.name + "/" + artifact.name, path, artifact);
        if (!error.empty()) {
            SetStatusMessage(error);
            AnofoxTrace(AnofoxLogLevel::Error, "ner: " + error);
            return false;
        }
    }
    return true;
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
// The client context of the innermost NERInterruptScope of this thread (nullptr: none)
thread_local ClientContext *ner_interrupt_context = nullptr;
} // namespace

NERInterruptScope::NERInterruptScope(ClientContext *context) : previous_(ner_interrupt_context) {
    ner_interrupt_context = context;
}

NERInterruptScope::~NERInterruptScope() {
    ner_interrupt_context = previous_;
}

int NERInterruptScope::ThreadBudget() {
    const auto cores = (std::max)(1, ::anofox::ggml_adapter::PhysicalCpuCores());
    if (!ner_interrupt_context) return cores;
    // NumberOfThreads() is int32_t on DuckDB v1.5.x and idx_t on 2.0.
    const auto threads = static_cast<idx_t>(TaskScheduler::GetScheduler(*ner_interrupt_context).NumberOfThreads());
    return static_cast<int>((std::min)(static_cast<idx_t>(cores), (std::max)(idx_t(1), threads)));
}

void NERInterruptScope::Check() {
    if (ner_interrupt_context && ner_interrupt_context->IsInterrupted()) {
        AnofoxTrace(AnofoxLogLevel::Debug, "ner: query interrupted, stopping inference");
        throw InterruptException();
    }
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
    auto previous = max_batch_size_.load(std::memory_order_relaxed);
    while (previous < batch && !max_batch_size_.compare_exchange_weak(previous, batch, std::memory_order_relaxed)) {
    }
}

std::vector<NEREntity> NERModelManager::RunSingleInference(const std::string &text) {
#if HAVE_NER_GGML
    // Check cache first. Get/Put are fully synchronized internally and Put is
    // a safe no-op when the capacity is 0, so no unsynchronized
    // Capacity() pre-check is needed (issue #50)
    if (result_cache_) {
        auto cached = result_cache_->Get(text);
        if (cached) {
            AnofoxTrace(AnofoxLogLevel::Debug, "ner: Cache hit");
            return *cached;
        }
    }

    // Before the (slow) inference, outside the try below, which turns errors into "no entities"
    NERInterruptScope::Check();

    try {
        // tokenizer_ and model_ are immutable once status_ is
        // LOADED (checked by the callers), so reading them here is safe
        if (!tokenizer_ || !tokenizer_->IsLoaded()) {
            AnofoxTrace(AnofoxLogLevel::Error, "ner: Tokenizer not loaded");
            return {};
        }

        // Tokenize input; ids and offsets are returned by value so no
        // tokenizer state is shared between concurrent calls (issue #50)
        TokenizedInput tokenized = tokenizer_->Encode(text);
        if (tokenized.ids.size() < 2) {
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
        if (result_cache_) {
            result_cache_->Put(text, entities);
        }

        return entities;

    } catch (const InterruptException &) {
        throw;
    } catch (const std::exception &e) {
        AnofoxTrace(AnofoxLogLevel::Error, "ner: Inference error: " + std::string(e.what()));
        return {};
    }
#else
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

std::vector<NEREntity> NERModelManager::ExtractEntities(const std::string &text) {
#if HAVE_NER_GGML
    if (const auto result = NERResultScope::Lookup(text)) return *result;
    // A value without any word (hex digests, ids, numbers) holds nothing the
    // model could tag; skipping it saves a full inference per value
    if (!IsAvailable() || !HasNaturalLanguageWord(text)) {
        return {};
    }
    return RunSingleInference(text);
#else
    return {};
#endif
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

size_t NERModelManager::GetCacheSize() const {
    if (result_cache_) {
        return result_cache_->Size();
    }
    return 0;
}

size_t NERModelManager::GetCacheCapacity() const {
    if (result_cache_) {
        return result_cache_->Capacity();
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
    if (result_cache_) {
        result_cache_->Clear();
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
            hint = " Fix the cause shown by anofox_ner_status(): SET anofox_ner_device or anofox_ner_model makes the "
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
    std::lock_guard<std::mutex> lock(state_mutex_);
    return device_name_;
}

void NERModelManager::SetModelBaseUrl(const std::string &base) {
    { std::lock_guard<std::mutex> lock(state_mutex_); model_base_url_ = base; }
    RequestReload("anofox_ner_model_base_url changed");
}

// ============================================================================
// Batch Processing
// ============================================================================

std::vector<std::vector<NEREntity>> NERModelManager::ExtractEntitiesBatch(
    const std::vector<std::string> &texts
) {
    std::vector<std::vector<NEREntity>> all_results(texts.size());

#if HAVE_NER_GGML
    if (!IsAvailable() || texts.empty()) {
        return all_results;
    }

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
        if (result_cache_) {
            auto hit = result_cache_->Get(texts[i]);
            if (hit) {
                all_results[i] = std::move(*hit);
                cached[i] = true;
                continue;
            }
        }
        const auto full = tokenizer_->Encode(texts[i]);
        if (full.ids.size() < 2) continue;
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
            all_results[i] = RunSingleInference(texts[i]);
        } else {
            if (windowed[i]) all_results[i] = CombineWindowEntities(std::move(all_results[i]), texts[i]);
            if (result_cache_) result_cache_->Put(texts[i], all_results[i]);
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

void SetNERCacheSizeOption(ClientContext &context, SetScope scope, Value &parameter) {
    if (parameter.IsNull()) {
        throw InvalidInputException("anofox_ner_cache_size cannot be NULL");
    }
    auto value = BigIntValue::Get(parameter);
    if (value < 0) {
        throw InvalidInputException("anofox_ner_cache_size cannot be negative");
    }
    NERModelManager::Instance().SetCacheCapacity(static_cast<size_t>(value));
}

void SetNERModelOption(ClientContext &context, SetScope scope, Value &parameter) {
    if (parameter.IsNull()) {
        throw InvalidInputException("anofox_ner_model cannot be NULL");
    }
    auto model_name = StringValue::Get(parameter);

    // Validate model name against the metadata registry: only models whose
    // assets are actually downloadable are listed (issue #56)
    if (!GetModelMetadata(model_name)) {
        throw InvalidInputException(
            "Unsupported NER model: " + model_name + ". Valid models: " + GetValidModelNames());
    }

    // Switching models after the model has been loaded (or while a load is in
    // progress) is rejected instead of silently doing nothing: the #50
    // architecture treats compiled model and tokenizer as immutable once
    // LOADED is published, so a hot swap is not safe (issue #56)
    auto snapshot = NERModelManager::Instance().GetStatusSnapshot();
    const bool load_active = snapshot.status == NERStatus::LOADED ||
                             snapshot.status == NERStatus::DOWNLOADING;
    if (load_active && model_name != snapshot.model_name) {
        throw InvalidInputException(
            "anofox_ner_model cannot be changed after the NER model has been loaded "
            "(currently '" + snapshot.model_name + "'). Restart the process to switch models.");
    }

    // Store the new model name; it takes effect on the first model load
    SetCurrentModelName(model_name);

    AnofoxTrace(AnofoxLogLevel::Info,
                "ner: Model set to '" + model_name + "' (takes effect on first model load)");

    // A load that failed (or found no assets) with the previous setting is
    // retried by the next detection
    NERModelManager::Instance().RequestReload("anofox_ner_model set");
}

void SetNERAutoDownloadOption(ClientContext &context, SetScope scope, Value &parameter) {
    if (parameter.IsNull()) {
        throw InvalidInputException("anofox_ner_auto_download cannot be NULL");
    }
    NERModelManager::Instance().SetAutoDownload(BooleanValue::Get(parameter));
}

void SetNERDeviceOption(ClientContext &context, SetScope scope, Value &parameter) {
    if (parameter.IsNull()) {
        throw InvalidInputException("anofox_ner_device cannot be NULL");
    }
    auto device_name = NERModelManager::ValidateDeviceSetting(StringValue::Get(parameter));
    NERModelManager::Instance().SetDevice(device_name);
    parameter = Value(device_name);
}

void SetNERModelBaseUrlOption(ClientContext &, SetScope, Value &parameter) {
    if (parameter.IsNull()) throw InvalidInputException("anofox_ner_model_base_url cannot be NULL");
    const auto url = StringValue::Get(parameter);
    if (url.empty()) throw InvalidInputException("anofox_ner_model_base_url cannot be empty");
    NERModelManager::Instance().SetModelBaseUrl(url);
}

void SetNERRequiredOption(ClientContext &context, SetScope scope, Value &parameter) {
    if (parameter.IsNull()) {
        throw InvalidInputException("anofox_ner_required cannot be NULL");
    }
    const bool required = BooleanValue::Get(parameter);
    NERModelManager::Instance().SetRequired(required);
    AnofoxTrace(AnofoxLogLevel::Info, std::string("ner: Model ") + (required ? "required" : "optional") +
                                          " for NER-based PII detection");
}

} // anonymous namespace

void RegisterNEROptions(ExtensionLoader &loader) {
    auto &config = DBConfig::GetConfig(loader.GetDatabaseInstance());

    config.AddExtensionOption("anofox_ner_model_base_url",
                              "Base URL for verified NER artifacts (https:// or file://)",
                              LogicalTypeId::VARCHAR, Value(NER_MODEL_BASE_URL), SetNERModelBaseUrlOption);

    config.AddExtensionOption("anofox_ner_cache_size",
                              "LRU cache size for NER results (0 to disable)",
                              LogicalTypeId::BIGINT,
                              Value::BIGINT(static_cast<int64_t>(NERModelManager::DEFAULT_CACHE_SIZE)),
                              SetNERCacheSizeOption);

    config.AddExtensionOption("anofox_ner_model",
                              "NER model to use: " + DescribeSupportedModels() +
                                  "; must be set before the model is first loaded",
                              LogicalTypeId::VARCHAR,
                              Value(NER_DEFAULT_MODEL),
                              SetNERModelOption);

    config.AddExtensionOption("anofox_ner_auto_download",
                              "Download the NER model (66-178 MB, see anofox_ner_model) from Hugging Face on first use when it is not "
                              "on disk; false skips NER-based detection instead (offline use: NAME falls back to "
                              "a name dictionary, ORGANIZATION, LOCATION and MISC are not detected)",
                              LogicalTypeId::BOOLEAN,
                              Value::BOOLEAN(true),
                              SetNERAutoDownloadOption);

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
