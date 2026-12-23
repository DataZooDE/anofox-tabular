// Mapping lifetime and platform handling adapted from DataZoo's anofox-decide
// src/decide_safetensors.cpp (itself adapted from anofox-tabfm). Packed tensor
// License: licenses/anofox-decide-MIT.txt.
// Packed tensor validation follows tools/export_ner/lower_check/main.cpp, format v2.
#include "anofox_text_runtime.hpp"
#include "anofox_text_weight_layout.hpp"
#include "anofox_ner_profile.hpp"
#include "anofox_trace.hpp"
#include "anofox_ggml_adapter/ggml_lower.hpp"
#include "anofox_ggml_adapter/devices.hpp"
#include "anofox_ggml_adapter/cpu_support.hpp"
#include "yyjson.hpp"

#include <cctype>
#include <algorithm>
#include <chrono>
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

#include "duckdb.hpp"
#include "duckdb_compat.hpp"
#include <regex>
#ifdef _WIN32
#include <io.h>
#endif
#include "duckdb/parallel/task_scheduler.hpp"
#include "anofox_curl_ca.hpp"
#include <openssl/evp.h>
#include <curl/curl.h>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <random>
#include <cstdio>

namespace duckdb {
namespace anofox {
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

// Artifacts are hashed in bounded chunks: verifying a model never allocates another
// weight buffer, and an interrupt is noticed between chunks.
constexpr size_t HASH_CHUNK_BYTES = 65536;
class ArtifactHash {
public:
    ArtifactHash()
        : hash_(EVP_MD_CTX_new(), EVP_MD_CTX_free),
          ready_(hash_ && EVP_DigestInit_ex(hash_.get(), EVP_sha256(), nullptr) == 1) {}
    bool Ready() const { return ready_; }
    bool Update(const void *data, size_t size) { return EVP_DigestUpdate(hash_.get(), data, size) == 1; }
    // Compares with the registered digest; empty on success.
    std::string Finish(const TextArtifact &artifact) {
        unsigned char digest[EVP_MAX_MD_SIZE];
        unsigned int length = 0;
        if (EVP_DigestFinal_ex(hash_.get(), digest, &length) != 1) return "Cannot hash " + artifact.name;
        std::ostringstream hex;
        for (unsigned int i = 0; i < length; ++i) hex << std::hex << std::setw(2) << std::setfill('0') << unsigned(digest[i]);
        return hex.str() == artifact.sha256 ? "" : "SHA256 mismatch for " + artifact.name;
    }
private:
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> hash_;
    bool ready_;
};

} // namespace

std::string VerifyArtifact(const std::string &path, const TextArtifact &artifact) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec) return "Cannot stat " + artifact.name + ": " + ec.message();
    if (size != artifact.size) return "Size mismatch for " + artifact.name;
    std::ifstream file(path, std::ios::binary);
    ArtifactHash hash;
    if (!file || !hash.Ready()) return "Cannot verify " + artifact.name;
    char buffer[HASH_CHUNK_BYTES];
    while (file.read(buffer, sizeof(buffer)) || file.gcount()) {
        TextInterruptScope::Check();
        if (!hash.Update(buffer, static_cast<size_t>(file.gcount()))) return "Cannot hash " + artifact.name;
    }
    if (file.bad()) return "Cannot read " + artifact.name;
    return hash.Finish(artifact);
}

std::string VerifyArtifactBytes(const uint8_t *data, size_t size, const TextArtifact &artifact) {
    if (size != artifact.size) return "Size mismatch for " + artifact.name;
    if (!data && size) return "Cannot read " + artifact.name;
    ArtifactHash hash;
    if (!hash.Ready()) return "Cannot verify " + artifact.name;
    for (size_t offset = 0; offset < size;) {
        TextInterruptScope::Check();
        const auto bytes = (std::min)(HASH_CHUNK_BYTES, size - offset);
        if (!hash.Update(data + offset, bytes)) return "Cannot hash " + artifact.name;
        offset += bytes;
    }
    return hash.Finish(artifact);
}

bool IsTextModelURL(const std::string &url) {
    if (url.rfind("https://", 0) == 0) return true;
    if (url.rfind("file://", 0) != 0) return false;
    // A Windows drive-letter path (file://C:/... or file://C:\...) names a local
    // file, not a host; a separator must follow so C:otherhost stays rejected.
    const auto isSep = [](char c) { return c == '/' || c == '\\'; };
    if (url.size() > 10 && std::isalpha(static_cast<unsigned char>(url[7])) && url[8] == ':' && isSep(url[9])) {
        return !isSep(url[10]);
    }
    const auto path = url.find('/', 7);
    if (path == std::string::npos) return false;
    auto host = url.substr(7, path - 7);
    std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) {
        return c >= 'A' && c <= 'Z' ? char(c + ('a' - 'A')) : char(c);
    });
    if (!host.empty() && host != "localhost") return false;
    // A hostless UNC path can still trigger SMB on Windows, including when
    // curl decodes the leading separator. Only local filesystem paths qualify.
    const auto next = path + 1;
    if (next < url.size() && (url[next] == '/' || url[next] == '\\')) return false;
    if (url.compare(next, 3, "%2f") == 0 || url.compare(next, 3, "%2F") == 0 ||
        url.compare(next, 3, "%5c") == 0 || url.compare(next, 3, "%5C") == 0) return false;
    return true;
}

std::string ResolveModelBase(const TextModelMetadata &model, const std::string &overrideBase) {
    auto base = overrideBase.empty() ? model.base_url : overrideBase;
    if (!IsTextModelURL(base)) throw InvalidInputException("text: model base must use https:// or file:// with an empty host or localhost; UNC paths are not allowed");
    if (base.back() != '/') base += '/';
    return base;
}

void RequireTextExternalAccess(ClientContext &context, const std::string &operation) {
    // Both supported DuckDB lines expose this setting through the context API;
    // its internal DBConfig field layout is deliberately not depended on.
    Value enabled;
    if (!duckdb_compat::TryGetContextSetting(context, "enable_external_access", enabled) ||
        enabled.IsNull() || !BooleanValue::Get(enabled)) {
        throw PermissionException(operation + ": enable_external_access is false");
    }
}

namespace {
struct TransferState {
    FILE *file;
    uint64_t limit;
    CURL *curl;
    uint64_t written = 0;       // bytes in the file, over all attempts
    uint64_t resume_offset = 0; // bytes this attempt asked the server to skip
    bool resume_checked = false, discard = false, oversized = false;
};
// Drops everything received so far, so that the next byte written is byte 0.
bool RestartTransfer(TransferState &state) {
    if (fflush(state.file) != 0) return false;
    rewind(state.file);
#ifdef _WIN32
    if (_chsize_s(_fileno(state.file), 0) != 0) return false;
#else
    if (ftruncate(fileno(state.file), 0) != 0) return false;
#endif
    state.written = state.resume_offset = 0;
    return true;
}
size_t WriteModelData(void *data, size_t size, size_t count, void *opaque) {
    auto &state = *static_cast<TransferState *>(opaque);
    if (size && count > SIZE_MAX / size) return 0;
    const auto bytes = size * count;
    if (state.resume_offset && !state.resume_checked) {
        // Ignore 3xx redirect bodies before judging the final response; only 206 continues
        // the file, while 200 means the server ignored Range and is resending byte 0.
        long status = 0;
        curl_easy_getinfo(state.curl, CURLINFO_RESPONSE_CODE, &status);
        if (status >= 300 && status < 400) return bytes;
        state.resume_checked = true;
        if (status == 200) {
            if (!RestartTransfer(state)) return 0;
        } else if (status != 206) {
            state.discard = true;
        }
    }
    if (state.discard) return bytes;
    if (bytes > state.limit - state.written) { state.oversized = true; return 0; }
    const auto written = fwrite(data, 1, bytes, state.file);
    state.written += written;
    return written;
}
int TransferProgress(void *, curl_off_t, curl_off_t, curl_off_t, curl_off_t) noexcept {
    return TextInterruptScope::IsInterrupted() ? 1 : 0;
}
// Failures another attempt can fix. TLS, size, write and callback errors and other
// 4xx responses are final. The HTTP/2 codes are enumerators, not macros, and older
// than the CURLOPT_PROTOCOLS_STR this file already requires.
bool IsTransientFailure(CURL *curl, CURLcode result) {
    switch (result) {
    case CURLE_OPERATION_TIMEDOUT:
    case CURLE_COULDNT_CONNECT:
    case CURLE_COULDNT_RESOLVE_HOST:
    case CURLE_COULDNT_RESOLVE_PROXY:
    case CURLE_PARTIAL_FILE:
    case CURLE_RECV_ERROR:
    case CURLE_SEND_ERROR:
    case CURLE_GOT_NOTHING:
    case CURLE_HTTP2:
    case CURLE_HTTP2_STREAM:
        return true;
    case CURLE_HTTP_RETURNED_ERROR: {
        long status = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        return status == 408 || status == 429 || (status >= 500 && status < 600);
    }
    default:
        return false;
    }
}
void InterruptibleSleep(std::chrono::milliseconds duration) {
    const auto deadline = std::chrono::steady_clock::now() + duration;
    while (std::chrono::steady_clock::now() < deadline) {
        TextInterruptScope::Check();
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    TextInterruptScope::Check();
}

ClientContext &RequireDownloadContext(ClientContext *context, const std::string &operation) {
    auto *effective = context ? context : TextInterruptScope::Context();
    if (!effective)
        throw PermissionException(operation + ": no ClientContext available to verify enable_external_access");
    return *effective;
}
// Without a context enable_external_access cannot be read: only a legacy caller
// gets here with null, and only its local file:// URLs may proceed.
void RequireDownloadAccess(ClientContext *context, const std::string &operation, const std::string &url) {
    if (!context && url.rfind("file://", 0) == 0) return;
    RequireTextExternalAccess(RequireDownloadContext(context, operation), operation);
}

// Atomically replaces dest; an existing file survives a failure.
std::error_code PublishFile(const std::string &from, const std::string &dest) {
    std::error_code ec;
    std::filesystem::rename(from, dest, ec);
#ifdef _WIN32
    if (ec && MoveFileExW(std::filesystem::path(from).wstring().c_str(), std::filesystem::path(dest).wstring().c_str(),
                          MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        ec.clear();
    }
#endif
    return ec;
}

std::string DownloadFile(ClientContext *context, const std::string &url, const std::string &dest,
                         const TextArtifact &artifact) {
    if (!IsTextModelURL(url)) return "text: model URL must use https:// or file:// with an empty host or localhost; UNC paths are not allowed";
    RequireDownloadAccess(context, "text model download", url);
    TextInterruptScope::Check();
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
        const auto maxSize = artifact.size > uint64_t(INT64_MAX) / 6 * 5 ? uint64_t(INT64_MAX) :
                             artifact.size + artifact.size / 5;
        TransferState transfer {file.get(), maxSize, curl.get()};
        curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, WriteModelData);
        curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &transfer);
        if (curl_easy_setopt(curl.get(), CURLOPT_PROTOCOLS_STR, "https,file") != CURLE_OK ||
            curl_easy_setopt(curl.get(), CURLOPT_REDIR_PROTOCOLS_STR, "https") != CURLE_OK ||
            curl_easy_setopt(curl.get(), CURLOPT_MAXREDIRS, 5L) != CURLE_OK ||
            curl_easy_setopt(curl.get(), CURLOPT_MAXFILESIZE_LARGE, static_cast<curl_off_t>(maxSize)) != CURLE_OK) {
            return "Cannot configure secure download of " + artifact.name;
        }
        curl_easy_setopt(curl.get(), CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(curl.get(), CURLOPT_XFERINFOFUNCTION, TransferProgress);
        curl_easy_setopt(curl.get(), CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_CONNECTTIMEOUT, 30L);
        // Abort a stalled transfer, not a slow one: model weights exceed 1 GB.
        curl_easy_setopt(curl.get(), CURLOPT_LOW_SPEED_LIMIT, 1024L);
        curl_easy_setopt(curl.get(), CURLOPT_LOW_SPEED_TIME, 60L);
        curl_easy_setopt(curl.get(), CURLOPT_FAILONERROR, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl.get(), CURLOPT_SSL_VERIFYHOST, 2L);
        ConfigureCurlCaBundle(curl.get(), "text");
        constexpr int MAX_ATTEMPTS = 3;
        const bool remote = url.rfind("https://", 0) == 0;
        for (int attempt = 0;; ++attempt) {
            const auto result = curl_easy_perform(curl.get());
            TextInterruptScope::Check();
            if (transfer.oversized || result == CURLE_FILESIZE_EXCEEDED) return artifact.name + ": exceeds maximum download size";
            if (result == CURLE_OK) break;
            // libcurl reports a server that ignores the range of a resumed request this way.
            const bool rangeRefused = result == CURLE_RANGE_ERROR && transfer.resume_offset > 0;
            if (!remote || attempt + 1 >= MAX_ATTEMPTS || !(rangeRefused || IsTransientFailure(curl.get(), result))) {
                return artifact.name + ": " + curl_easy_strerror(result) + CurlCaErrorHint(result);
            }
            if (rangeRefused) {
                if (!RestartTransfer(transfer)) return "Cannot restart download of " + artifact.name;
            } else if (fflush(file.get()) != 0) {
                return "Cannot flush " + artifact.name;
            }
            // Nothing is left to request; the checksum below decides about the content.
            if (transfer.written >= artifact.size) break;
            transfer.resume_offset = transfer.written;
            transfer.resume_checked = transfer.discard = false;
            if (curl_easy_setopt(curl.get(), CURLOPT_RESUME_FROM_LARGE,
                                 static_cast<curl_off_t>(transfer.resume_offset)) != CURLE_OK) {
                return "Cannot resume download of " + artifact.name;
            }
            AnofoxTrace(AnofoxLogLevel::Warn, "text: download of " + artifact.name + " failed (" +
                        curl_easy_strerror(result) + "), attempt " + std::to_string(attempt + 2) + " of " +
                        std::to_string(MAX_ATTEMPTS) + " continues at byte " + std::to_string(transfer.resume_offset));
            if (!rangeRefused) InterruptibleSleep(std::chrono::seconds(2 << attempt));
        }
        if (fflush(file.get()) != 0 || ferror(file.get())) return "Cannot flush " + artifact.name;
#ifdef _WIN32
        if (_commit(_fileno(file.get())) != 0) return "Cannot sync " + artifact.name;
#else
        if (fsync(fileno(file.get())) != 0) return "Cannot sync " + artifact.name;
#endif
    }
    auto error = VerifyArtifact(tmp, artifact);
    if (!error.empty()) return error;
    const auto ec = PublishFile(tmp, dest);
    if (ec && !VerifyArtifact(dest, artifact).empty()) return "Cannot publish " + artifact.name + ": " + ec.message();
    return "";
}
} // namespace

std::string DownloadToFileAtomic(ClientContext *context, const std::string &url, const std::string &dest,
                                 const TextArtifact &artifact) {
    auto &effective = RequireDownloadContext(context, "text model download");
    TextInterruptScope scope(&effective);
    return DownloadFile(&effective, url, dest, artifact);
}

std::string DownloadToFileAtomic(const std::string &url, const std::string &dest, const TextArtifact &artifact) {
    return DownloadFile(TextInterruptScope::Context(), url, dest, artifact);
}

namespace {
// The client context of the innermost TextInterruptScope of this thread (nullptr: none)
thread_local ClientContext *text_interrupt_context = nullptr;
// The artifact of the innermost TextExpectedWeightsScope of this thread (nullptr: none)
thread_local const TextArtifact *text_expected_weights = nullptr;
} // namespace

TextExpectedWeightsScope::TextExpectedWeightsScope(const TextArtifact *artifact) : previous_(text_expected_weights) {
    text_expected_weights = artifact;
}

TextExpectedWeightsScope::~TextExpectedWeightsScope() {
    text_expected_weights = previous_;
}

const TextArtifact *TextExpectedWeightsScope::Current() { return text_expected_weights; }

TextInterruptScope::TextInterruptScope(ClientContext *context) : previous_(text_interrupt_context) {
    text_interrupt_context = context;
}

TextInterruptScope::~TextInterruptScope() {
    text_interrupt_context = previous_;
}

ClientContext *TextInterruptScope::Context() { return text_interrupt_context; }
bool TextInterruptScope::IsInterrupted() noexcept {
    return text_interrupt_context && text_interrupt_context->IsInterrupted();
}

int TextInterruptScope::ThreadBudget() {
    const auto cores = (std::max)(1, ::anofox::ggml_adapter::PhysicalCpuCores());
    if (!text_interrupt_context) return cores;
    // NumberOfThreads() is int32_t on DuckDB v1.5.x and idx_t on 2.0.
    const auto threads = static_cast<idx_t>(TaskScheduler::GetScheduler(*text_interrupt_context).NumberOfThreads());
    return static_cast<int>((std::min)(static_cast<idx_t>(cores), (std::max)(idx_t(1), threads)));
}

void TextInterruptScope::Check() {
    if (text_interrupt_context && text_interrupt_context->IsInterrupted()) {
        AnofoxTrace(AnofoxLogLevel::Debug, "text: query interrupted, stopping inference");
        throw InterruptException();
    }
}

namespace {
constexpr const char *MAX_WORKERS_SETTING = "anofox_tab_text_max_workers";

void SetTextMaxWorkers(ClientContext &, SetScope, Value &value) {
    if (value.IsNull()) throw InvalidInputException("anofox_tab_text_max_workers cannot be NULL");
    const auto workers = value.GetValue<int64_t>();
    if (workers < 1 || workers > MAX_TEXT_MAX_WORKERS)
        throw InvalidInputException("anofox_tab_text_max_workers must be between 1 and 64");
}
} // namespace

void RegisterTextRuntimeOptions(ExtensionLoader &loader) {
    auto &config = DBConfig::GetConfig(loader.GetDatabaseInstance());
    ExtensionOption existing;
    if (config.TryGetExtensionOption(duckdb_compat::IdentifierType(MAX_WORKERS_SETTING), existing)) return;
    config.AddExtensionOption(duckdb_compat::IdentifierType(MAX_WORKERS_SETTING),
                              "Maximum workers per text pool (1 to 64): model executors, catalogue mapping and "
                              "deduplication scoring; model executors are sized when a model is loaded",
                              LogicalTypeId::INTEGER, Value::INTEGER(DEFAULT_TEXT_MAX_WORKERS), SetTextMaxWorkers);
}

int TextMaxWorkers(ClientContext *context) {
    auto *effective = context ? context : TextInterruptScope::Context();
    Value value;
    if (!effective || !duckdb_compat::TryGetContextSetting(*effective, MAX_WORKERS_SETTING, value) || value.IsNull())
        return DEFAULT_TEXT_MAX_WORKERS;
    return static_cast<int>((std::max)(int64_t(1), (std::min)(int64_t(MAX_TEXT_MAX_WORKERS), value.GetValue<int64_t>())));
}

InterruptibleSemaphore::InterruptibleSemaphore(size_t permits)
    : capacity_((std::max)(size_t(1), permits)), available_(capacity_) {}

InterruptibleSemaphore::Permit InterruptibleSemaphore::Acquire() {
    TextInterruptScope::Check();
    {
        std::unique_lock<std::mutex> lock(mutex_);
        while (!cv_.wait_for(lock, std::chrono::milliseconds(25), [&] { return available_ > 0; })) {
            lock.unlock();
            TextInterruptScope::Check();
            lock.lock();
        }
        --available_;
    }
    Permit permit(this);
    TextInterruptScope::Check(); // the permit is returned if this throws
    return permit;
}

void InterruptibleSemaphore::Release() noexcept {
    // Notify under the lock: the next holder may destroy the semaphore once it runs.
    std::lock_guard<std::mutex> lock(mutex_);
    ++available_;
    cv_.notify_one();
}

#include "anofox_text_registry.inc"
#include "anofox_text_embed_registry.inc"
#include "anofox_text_extract_registry.inc"

const std::vector<TextModelMetadata> &GetTextModels() {
    static const std::vector<TextModelMetadata> models = [] {
        auto result = TEXT_MODELS;
        result.insert(result.end(), EMBED_MODELS.begin(), EMBED_MODELS.end());
        result.insert(result.end(), EXTRACT_MODELS.begin(), EXTRACT_MODELS.end());
        return result;
    }();
    return models;
}

const TextModelMetadata *FindTextModel(const std::string &name) {
    for (const auto &model : GetTextModels()) if (model.name == name) return &model;
    return nullptr;
}

const TextArtifact *FindTextWeightsArtifact(const TextModelMetadata &model) {
    for (const auto &file : model.files) if (std::filesystem::path(file.name).extension() == ".safetensors") return &file;
    return nullptr;
}

std::string TextModelNames(const std::string &task) {
    std::string names;
    for (const auto &model : GetTextModels()) {
        if (!task.empty() && model.task != task) continue;
        if (!names.empty()) names += ", ";
        names += model.name;
    }
    return names;
}

void ValidateTextModel(const TextModelMetadata &model) {
    static const std::regex component("[A-Za-z0-9][A-Za-z0-9._-]*");
    if (!std::regex_match(model.name, component) || !std::regex_match(model.format, component) || model.files.empty())
        throw InternalException("text: invalid model registry entry: " + model.name);
    for (const auto &file : model.files) {
        if (file.name.empty() || file.name.find('\\') != std::string::npos || file.name.find(':') != std::string::npos ||
            std::filesystem::path(file.name).is_absolute()) throw InternalException("text: invalid artifact path");
        for (const auto &part : std::filesystem::path(file.name))
            if (part == ".." || part == ".") throw InternalException("text: invalid artifact path");
    }
}

std::filesystem::path TextModelDir(const TextModelMetadata &model) {
    ValidateTextModel(model);
#ifdef _WIN32
    const char *home = std::getenv("USERPROFILE");
#else
    const char *home = std::getenv("HOME");
#endif
    if (!home) return {};
    return std::filesystem::path(home) / ".duckdb" / "extensions" / "anofox" /
           (model.task == "ner" ? "ner" : "text") / model.name / model.format;
}

bool TextModelAssetsOnDisk(const TextModelMetadata &model, const std::filesystem::path &directory) {
    ValidateTextModel(model);
    std::error_code ec;
    for (const auto &file : model.files) {
        if (!std::filesystem::is_regular_file(directory / file.name, ec) || ec ||
            std::filesystem::file_size(directory / file.name, ec) != file.size || ec) return false;
    }
    return true;
}

std::string TextRuntimeUnavailableReason() {
#if HAVE_NER_GGML
    return ::anofox::ggml_adapter::UnsupportedCpuReason();
#else
    return "ggml is not compiled for this platform";
#endif
}

std::unique_lock<std::mutex> LockInterruptibly(std::mutex &mutex) {
    std::unique_lock<std::mutex> lock(mutex, std::defer_lock);
    constexpr std::chrono::microseconds MAX_BACKOFF {25000};
    for (std::chrono::microseconds backoff {200}; !lock.try_lock(); backoff = (std::min)(MAX_BACKOFF, backoff * 2)) {
        TextInterruptScope::Check();
        std::this_thread::sleep_for(backoff);
    }
    TextInterruptScope::Check();
    return lock;
}

std::string TextModelProvisioningHint(const TextModelMetadata &model, bool auto_download,
                                      const std::string &override_base) {
    if (!auto_download) {
        if (!model.base_url.empty() || !override_base.empty()) {
            const char *source = override_base.empty() ? "pinned mirror" : "configured mirror";
            return "model '" + model.name +
                   "' is not cached and anofox_tab_text_auto_download is false. "
                   "SET anofox_tab_text_auto_download = true to download from the " +
                   std::string(source) + ", or call text_download_model('" + model.name + "').";
        }
        return "model '" + model.name +
               "' is not cached, anofox_tab_text_auto_download is false, and no mirror is configured. "
               "Set anofox_tab_text_model_base_url to a verified file:// or https:// mirror, then call text_download_model('" +
               model.name + "').";
    }
    return "Set anofox_tab_text_model_base_url to a verified file:// or https:// mirror, then call text_download_model('" +
           model.name + "').";
}

namespace {
std::string DownloadModel(ClientContext *context, const TextModelMetadata &model, const std::filesystem::path &directory,
                          const std::string &overrideBase, const std::function<void(const std::string &)> &progress) {
    // Serializes provisioning only. Inference and executor admission never take
    // this lock. Atomic rename also protects readers in other processes.
    static InterruptibleMutex downloadMutex;
    auto lock = LockInterruptibly(downloadMutex);
    if (directory.empty()) return "Cannot determine model directory (HOME/USERPROFILE not set)";
    ValidateTextModel(model);
    if (overrideBase.empty() && model.base_url.empty()) {
        bool verified = true;
        for (const auto &artifact : model.files) {
            TextInterruptScope::Check();
            if (!VerifyArtifact((directory / artifact.name).string(), artifact).empty()) { verified = false; break; }
        }
        if (verified) return "";
        return "model has no published mirror. " + TextModelProvisioningHint(model);
    }
    if (!IsTextModelURL(overrideBase.empty() ? model.base_url : overrideBase)) return "text: model base must use https:// or file:// with an empty host or localhost; UNC paths are not allowed";
    auto base = ResolveModelBase(model, overrideBase);
    std::error_code ec;
    for (const auto &artifact : model.files) {
        TextInterruptScope::Check();
        const auto path = (directory / artifact.name).string();
        const auto url = base + model.name + "/" + artifact.name;
        if (std::filesystem::exists(path, ec)) {
            const auto error = VerifyArtifact(path, artifact);
            if (error.empty()) continue;
            RequireDownloadAccess(context, "text model repair", url);
            // The corrupt file stays in place until a verified download replaces it.
            AnofoxTrace(AnofoxLogLevel::Warn, "text: " + error + "; repairing " + model.name);
        }
        if (ec) return "Cannot inspect " + artifact.name + ": " + ec.message();
        RequireDownloadAccess(context, "text model download", url);
        std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
        if (ec) return "Cannot create model directory: " + ec.message();
        if (progress) progress(artifact.name);
        AnofoxTrace(AnofoxLogLevel::Info, "text: Downloading verified artifact " + model.name + "/" + artifact.name);
        const auto error = DownloadFile(context, url, path, artifact);
        if (!error.empty()) {
            AnofoxTrace(AnofoxLogLevel::Error, "text: " + error);
            return error;
        }
    }
    return "";
}
} // namespace

std::string DownloadTextModel(ClientContext *context, const TextModelMetadata &model,
                              const std::filesystem::path &directory, const std::string &base,
                              std::function<void(const std::string &)> progress) {
    auto &effective = RequireDownloadContext(context, "text model download");
    TextInterruptScope scope(&effective);
    return DownloadModel(&effective, model, directory, base, progress);
}

std::string DownloadTextModel(const TextModelMetadata &model, const std::filesystem::path &directory,
                              const std::string &base, std::function<void(const std::string &)> progress) {
    return DownloadModel(TextInterruptScope::Context(), model, directory, base, progress);
}

namespace {
size_t OutputElements(const TextOutputSpec &output, size_t batch, size_t tokens) {
    if (output.name.empty() || output.shape.empty() || output.shape.front() != -1 || batch == 0 || tokens == 0 ||
        batch > static_cast<size_t>(INT64_MAX) || tokens > static_cast<size_t>(INT64_MAX)) {
        throw std::runtime_error("Invalid text output specification");
    }
    size_t count = 1;
    for (size_t i = 0; i < output.shape.size(); ++i) {
        auto dim = output.shape[i];
        if (i == 0) dim = static_cast<int64_t>(batch);
        else if (dim == -2) dim = static_cast<int64_t>(tokens);
        if (dim <= 0 || count > SIZE_MAX / static_cast<size_t>(dim)) {
            throw std::runtime_error("Invalid text output dimension: " + output.name);
        }
        count *= static_cast<size_t>(dim);
    }
    return count;
}
} // namespace

std::vector<int64_t> TextOutputSpec::Resolve(size_t batch, size_t tokens) const {
    OutputElements(*this, batch, tokens);
    auto resolved = shape;
    resolved[0] = static_cast<int64_t>(batch);
    for (size_t i = 1; i < resolved.size(); ++i) {
        if (resolved[i] == -2) resolved[i] = static_cast<int64_t>(tokens);
    }
    return resolved;
}

size_t TextOutputSpec::ElementsPerRow(size_t tokens) const {
    return OutputElements(*this, 1, tokens);
}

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
        throw std::runtime_error("Text model artifact is not a JSON object");
    }
    return doc;
}
yyjson_val *Field(yyjson_val *object, const std::string &key) {
    auto val = yyjson_obj_get(object, key.c_str());
    if (!val) throw std::runtime_error("Text model artifact missing field: " + key);
    return val;
}
std::string Text(yyjson_val *val) {
    if (!yyjson_is_str(val)) throw std::runtime_error("Text model artifact expected string");
    return std::string(yyjson_get_str(val), yyjson_get_len(val));
}
bool Boolean(yyjson_val *val) {
    if (!yyjson_is_bool(val)) throw std::runtime_error("Text model artifact expected boolean");
    return yyjson_get_bool(val);
}
std::vector<int64_t> Shape(yyjson_val *val) {
    if (!yyjson_is_arr(val)) throw std::runtime_error("Text model artifact expected integer array");
    std::vector<int64_t> result;
    for (size_t i = 0; i < yyjson_arr_size(val); ++i) {
        auto item = yyjson_arr_get(val, i);
        if (!yyjson_is_int(item) || yyjson_get_sint(item) < 0) {
            throw std::runtime_error("Text model artifact invalid dimension or offset");
        }
        result.push_back(yyjson_get_sint(item));
    }
    return result;
}

class MappedFile {
public:
    // An expected artifact rejects a file of another size before mapping it: empty
    // files cannot be mapped at all.
    explicit MappedFile(const std::string &path, const TextArtifact *expected = nullptr) {
        const auto checkSize = [&](uint64_t size) {
            if (expected && size != expected->size) throw TextArtifactError("Size mismatch for " + expected->name);
            if (size < 8) throw std::runtime_error("Invalid text model weights size");
        };
        // Construct handles before mapping; Reset also runs on partial failure.
        try {
#ifdef _WIN32
            const auto wide = std::filesystem::path(path).wstring();
            file_ = CreateFileW(wide.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file_ == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot open text model weights: " + path);
            LARGE_INTEGER length;
            if (!GetFileSizeEx(file_, &length) || length.QuadPart < 0) throw std::runtime_error("Invalid text model weights size");
            checkSize(static_cast<uint64_t>(length.QuadPart));
            size_ = static_cast<size_t>(length.QuadPart);
            mapping_ = CreateFileMappingW(file_, nullptr, PAGE_READONLY, 0, 0, nullptr);
            if (!mapping_) throw std::runtime_error("Cannot map text model weights: " + path);
            data_ = static_cast<const uint8_t *>(MapViewOfFile(mapping_, FILE_MAP_READ, 0, 0, 0));
            if (!data_) throw std::runtime_error("Cannot map text model weights: " + path);
#else
            fd_ = open(path.c_str(), O_RDONLY);
            if (fd_ < 0) throw std::runtime_error("Cannot open text model weights: " + path);
            struct stat st {};
            if (fstat(fd_, &st) || st.st_size < 0) throw std::runtime_error("Invalid text model weights size");
            checkSize(static_cast<uint64_t>(st.st_size));
            size_ = static_cast<size_t>(st.st_size);
            void *mapped = mmap(nullptr, size_, PROT_READ, MAP_PRIVATE, fd_, 0);
            if (mapped == MAP_FAILED) throw std::runtime_error("Cannot map text model weights: " + path);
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
    // Drop clean resident pages when the caller can tolerate later refaults.
    // Keep the mapping intact: a later reader would fault the same file values in.
    size_t ReleasePages(const float *data, size_t bytes) const noexcept {
#if !defined(_WIN32) && defined(MADV_DONTNEED)
        const auto base = reinterpret_cast<uintptr_t>(data_);
        const auto start = reinterpret_cast<uintptr_t>(data);
        if (start < base || start - base > size_ || bytes > size_ - (start - base)) return 0;
        const auto pageSize = sysconf(_SC_PAGESIZE);
        if (pageSize <= 0) return 0;
        const auto page = static_cast<uintptr_t>(pageSize);
        const auto padding = (page - start % page) % page;
        if (padding >= bytes) return 0;
        const auto alignedStart = start + padding;
        const auto alignedBytes = (bytes - padding) / page * page;
        // Never discard a boundary page shared with another tensor or the header.
        if (alignedBytes && madvise(reinterpret_cast<void *>(alignedStart), alignedBytes, MADV_DONTNEED) == 0)
            return alignedBytes;
#endif
        return 0;
    }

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

struct TextGgmlModel::Impl {
    // Declaration order matters: executor dies before its graph and mapped buffers.
    MappedFile weights;
    Doc header;
    Doc mapping;
    size_t dataOffset = 0;
    size_t maxTokens;
    ::anofox::onnxread::Graph graph;
    TextWeightLayouts weightLayouts;
    using Executor = ::anofox::ggml_adapter::GgmlExecutor;
    struct Job {
        bool isIntJob = false;
        bool trimAfterRun = false;
        std::map<std::string, TextIntInput> intInputs;
        std::vector<std::string> outputNames;
        std::promise<std::map<std::string, std::vector<float>>> intPromise;
        std::vector<int64_t> ids, segments;
        std::vector<size_t> lengths;
        size_t tokens = 0;
        // A coalescing waiter can retain a job after another worker completes
        // it and its caller returns. Keep metadata alive with the job itself.
        const std::shared_ptr<const TextOutputSpec> output;
        bool tokenTypes = false;
        bool coalesce = true;
        std::promise<std::vector<float>> promise;
        // Set by a caller that gave up; a job no worker has pulled yet is then skipped.
        std::atomic<bool> cancelled {false};
        std::chrono::steady_clock::time_point submitted = std::chrono::steady_clock::now();
        Job() : isIntJob(true) {}
        explicit Job(const std::shared_ptr<const TextOutputSpec> &spec) : output(spec) {}
        void Fail(const std::exception_ptr &error) {
            if (isIntJob) intPromise.set_exception(error);
            else promise.set_exception(error);
        }
    };
    // The pool is initialized once at load; callers only publish owned jobs.
    std::mutex queueMutex;
    std::condition_variable queueChanged;
    int budget = 0, intraThreads = 1;
    bool parallelRows = false;
    bool singleExecutor = false;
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

    void InitializePool(int requested) {
        budget = requested;
        // Short fp32 embedding rows scale better across independent executors:
        // two native threads per tiny forward add barriers and halve admission.
        // Single-window graphs (e.g. GLiNER2) prefer one executor with the full budget.
        int slots = 1;
        if (singleExecutor) {
            intraThreads = (std::max)(1, budget);
            slots = 1;
        } else {
            intraThreads = TextPoolIntraThreads(budget, parallelRows);
            slots = TextPoolSlots(budget, parallelRows, TextMaxWorkers());
        }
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
        AnofoxTrace(AnofoxLogLevel::Debug, "text: execution budget=" + std::to_string(budget) +
                    " executors=" + std::to_string(slots) + " threads_each=" + std::to_string(intraThreads));
    }

    size_t BatchLimit(size_t tokens) const {
        // Divide both the window and token budgets, so even a short full batch
        // exposes work to every executor without expanding activation memory.
        return (std::max)(size_t(1), (std::min)(size_t(32) / executors.size(), size_t(1024) / executors.size() / tokens));
    }

    // Requires queueMutex. Removes the jobs whose callers have given up.
    void DropCancelled() {
        for (auto it = queue.begin(); it != queue.end();) {
            if ((*it)->cancelled.load(std::memory_order_acquire)) {
                (*it)->Fail(std::make_exception_ptr(InterruptException()));
                it = queue.erase(it);
            } else ++it;
        }
    }

    void Work(Executor &executor) {
        for (;;) {
            std::list<std::shared_ptr<Job>> jobs;
            size_t rows = 0;
            {
                std::unique_lock<std::mutex> lock(queueMutex);
                queueChanged.wait(lock, [&] { return stopping || !queue.empty(); });
                if (queue.empty()) return;
                DropCancelled();
                if (queue.empty()) continue;
                const auto first = queue.front();
                if (first->isIntJob) {
                    jobs.splice(jobs.end(), queue, queue.begin());
                    rows = 1;
                } else {
                    const auto limit = BatchLimit(first->tokens);
                    // A short bounded dwell lets independent callers fill a partial
                    // batch; full batches and one-executor queries run immediately.
                    if (!stopping && first->coalesce && executors.size() > 1 && first->lengths.size() < limit) {
                        queueChanged.wait_until(lock, first->submitted + std::chrono::microseconds(500), [&] {
                            size_t available = 0;
                            for (const auto &job : queue) {
                                if (!job->isIntJob && job->coalesce && job->tokens == first->tokens &&
                                    *job->output == *first->output && job->tokenTypes == first->tokenTypes)
                                    available += job->lengths.size();
                            }
                            return stopping || available >= limit;
                        });
                        // Another worker may have consumed this queue while we waited.
                        DropCancelled();
                        if (queue.empty()) continue;
                        if (queue.front() != first) continue;
                    }
                    for (auto it = queue.begin(); it != queue.end();) {
                        const auto &job = *it;
                        if (!job->isIntJob && (job == first || (first->coalesce && job->coalesce)) &&
                            job->tokens == first->tokens && *job->output == *first->output &&
                            job->tokenTypes == first->tokenTypes && rows + job->lengths.size() <= limit) {
                            rows += job->lengths.size();
                            const auto selected = it++;
                            jobs.splice(jobs.end(), queue, selected);
                        } else ++it;
                    }
                }
            }
            const auto start = NERProfileEnabled() ? NERProfileMicros() : 0;
            const int active = activeThreads.fetch_add(intraThreads) + intraThreads;
            auto peak = peakThreads.load();
            while (peak < active && !peakThreads.compare_exchange_weak(peak, active)) {}
            try {
                const auto &first = *jobs.front();
                using namespace ::anofox::ggml_adapter;
                if (first.isIntJob) {
                    GgmlRunOptions options;
                    options.outputs = first.outputNames;
                    for (const auto &kv : first.intInputs) {
                        options.int_inputs[kv.first] = {kv.second.shape, kv.second.values};
                    }
                    auto outputs = executor.Run({}, options);
                    std::map<std::string, std::vector<float>> result;
                    for (const auto &name : first.outputNames) {
                        auto it = outputs.find(name);
                        if (it == outputs.end() || it->second.data.empty() ||
                            !std::all_of(it->second.data.begin(), it->second.data.end(),
                                         [](float v) { return std::isfinite(v); })) {
                            throw std::runtime_error("Invalid ggml text output: " + name);
                        }
                        result.emplace(name, std::move(it->second.data));
                    }
                    if (first.trimAfterRun) executor.Trim();
                    if (recordBatch) recordBatch(1);
                    jobs.front()->intPromise.set_value(std::move(result));
                } else {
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
                            if (id < 0 || id >= (1 << 24)) throw std::runtime_error("Invalid text model token ID");
                            ids.data.push_back(static_cast<float>(id));
                        }
                        for (auto length : job->lengths) {
                            mask.data.insert(mask.data.end(), length, 1.0f);
                            mask.data.insert(mask.data.end(), first.tokens - length, 0.0f);
                            valid += length;
                        }
                    }
                    if (first.tokenTypes) {
                        auto &segments = inputs["token_type_ids"];
                        segments.shape = shape;
                        segments.data.reserve(rows * first.tokens);
                        for (const auto &job : jobs) {
                            if (job->segments.empty()) segments.data.insert(segments.data.end(), job->ids.size(), 0.0f);
                            else for (auto segment : job->segments) segments.data.push_back(static_cast<float>(segment));
                        }
                    }
                    const auto before = NERProfileEnabled() ? executor.CompileCount() : 0;
                    auto outputs = executor.Run(inputs, {});
                    auto &logits = outputs.at(first.output->name);
                    if (logits.shape != first.output->Resolve(rows, first.tokens) ||
                        logits.data.size() != rows * first.output->ElementsPerRow(first.tokens) ||
                        !std::all_of(logits.data.begin(), logits.data.end(), [](float v) { return std::isfinite(v); }))
                        throw std::runtime_error("Invalid ggml text output: " + first.output->name);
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
                        const auto count = job->lengths.size() * job->output->ElementsPerRow(job->tokens);
                        parts.emplace_back(logits.data.begin() + offset, logits.data.begin() + offset + count);
                        offset += count;
                    }
                    // Finish allocating before fulfilling any promise, so an allocation
                    // failure can be delivered to every member of the combined batch.
                    size_t part = 0;
                    for (const auto &job : jobs) job->promise.set_value(std::move(parts[part++]));
                }
            } catch (...) {
                for (const auto &job : jobs) job->Fail(std::current_exception());
            }
            activeThreads.fetch_sub(intraThreads);
        }
    }

    Impl(const std::string &model, const std::string &path, const TextModelResources &resources,
         std::function<void(size_t)> observer, const TextArtifact *expectedWeights)
        : weights(path, expectedWeights), maxTokens(resources.max_tokens), recordBatch(std::move(observer)) {
        if (expectedWeights) {
            const auto error = VerifyArtifactBytes(weights.Data(), weights.Size(), *expectedWeights);
            if (!error.empty()) throw TextArtifactError(error);
            // Hashing touched every page. Drop them again, so that loading does not keep
            // tensors resident that are copied or never read.
            weights.ReleasePages(reinterpret_cast<const float *>(weights.Data()), weights.Size());
        }
        const uint16_t endian = 1;
        if (*reinterpret_cast<const uint8_t *>(&endian) != 1) throw std::runtime_error("Text runtime requires little-endian weights");
        uint64_t headerSize = 0;
        for (size_t i = 0; i < 8; ++i) headerSize |= uint64_t(weights.Data()[i]) << (8 * i);
        if (headerSize > weights.Size() - 8 || headerSize > 100 * 1024 * 1024) {
            throw std::runtime_error("Invalid safetensors header length");
        }
        dataOffset = 8 + static_cast<size_t>(headerSize);
        header = Parse(reinterpret_cast<const char *>(weights.Data() + 8), headerSize);
        if (Text(Field(Field(yyjson_doc_get_root(header.get()), "__metadata__"), "format")) != resources.weights_format) {
            throw std::runtime_error("Unsupported text model safetensors format");
        }
        if (!resources.graph || !resources.tensor_map || maxTokens == 0) {
            throw std::runtime_error("Missing text model resources: " + model);
        }
        graph = ::anofox::onnxread::ParseModelBytes(reinterpret_cast<const uint8_t *>(resources.graph), resources.graph_size, model);
        mapping = Parse(resources.tensor_map, resources.tensor_map_size);
        auto root = yyjson_doc_get_root(mapping.get());
        auto version = Field(root, "format_version");
        if (!yyjson_is_int(version) || yyjson_get_sint(version) != 2 ||
            yyjson_obj_size(Field(root, "initializers")) != graph.initializers.size()) {
            throw std::runtime_error("Invalid text model tensor map format/count");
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
            if (ranges[i].first < ranges[i - 1].second) throw std::runtime_error("Overlapping text model weight ranges");
        }
        ::anofox::ggml_adapter::GgmlExecutorConfig config;
        if (!resources.quantize_f32_weights) {
            size_t releasedBytes = 0;
            weightLayouts = PrepareTextWeightLayouts(graph, [this](const auto &name, const auto &dims) -> const float * {
                auto weight = Lookup(name, dims);
                return weight.weight_type == ::anofox::ggml_adapter::WeightType::F32 ? weight.data : nullptr;
            }, [this, &releasedBytes](const float *data, size_t bytes) {
                releasedBytes += weights.ReleasePages(data, bytes);
            });
            size_t bytes = 0;
            for (const auto &layout : weightLayouts) bytes += layout.second.size() * sizeof(float);
            AnofoxTrace(AnofoxLogLevel::Info, "text: prepared fp32 layouts=" + std::to_string(weightLayouts.size()) +
                        " bytes=" + std::to_string(bytes) + " released_mapped_bytes=" + std::to_string(releasedBytes) +
                        " (shared across executors)");
        }
        config.threads = 1; // weight owner never executes; siblings own bounded native pools
        config.batch_invariant = resources.exact_batch_invariance;
        config.cache_entries = resources.cache_entries ? resources.cache_entries : 1; // bounded compiled graphs/arenas per executor
        config.weight_type = resources.quantize_f32_weights ? ::anofox::ggml_adapter::WeightType::Q8_0
                                                            : ::anofox::ggml_adapter::WeightType::F32;
        config.gather_weight_type = resources.quantize_gather_weights ? ::anofox::ggml_adapter::WeightType::Q8_0
                                                                      : ::anofox::ggml_adapter::WeightType::F32;
        config.weights = [this](const std::string &name, const std::vector<int64_t> &dims) {
            auto prepared = weightLayouts.find(name);
            if (prepared == weightLayouts.end()) return Lookup(name, dims);
            ::anofox::ggml_adapter::ExternalWeight weight;
            weight.data = prepared->second.data(); weight.count = prepared->second.size();
            return weight;
        };
        weightsOwner = std::make_unique<Executor>(graph, config);
        weightsOwner->PreloadWeights();
        AnofoxTrace(AnofoxLogLevel::Info, "text: ggml loaded " + model + " with " + std::to_string(config.threads) +
                    " weight-owner thread, shared " +
                    std::string(resources.quantize_f32_weights ? "q8_0/q6_K" : "f32") + " weights (" +
                    std::to_string(weightsOwner->ResidentWeightBytes()) + " bytes)");
        parallelRows = !resources.quantize_f32_weights;
        singleExecutor = resources.single_executor;
        InitializePool(TextInterruptScope::ThreadBudget());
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
            throw std::runtime_error(name + ": text model weight metadata mismatch");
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
                throw std::runtime_error(name + ": invalid packed text model tensor");
            }
            weight.weight_type = type == "q6_K" ? WeightType::Q6_K : WeightType::Q8_0;
            weight.bytes = bytes;
            weight.byte_size = length;
        } else {
            if (type != "f32" || dtype != "F32" || transposed || count > SIZE_MAX / 4 || length != count * 4 ||
                reinterpret_cast<uintptr_t>(bytes) % alignof(float) || shape != dims) {
                throw std::runtime_error(name + ": invalid float text model tensor");
            }
            weight.data = reinterpret_cast<const float *>(bytes);
        }
        return weight;
    }
};

TextGgmlModel::TextGgmlModel(const std::string &model, const std::string &weights, const TextModelResources &resources,
                         std::function<void(size_t)> recordBatch, const TextArtifact *expectedWeights)
    try : impl_(std::make_unique<Impl>(model, weights, resources, std::move(recordBatch), expectedWeights)) {}
    catch (const InterruptException &) {
        throw; // verification is interruptible; keep the cancellation recognizable
    }
    catch (const TextArtifactError &error) {
        throw TextArtifactError("text model '" + model + "': " + error.what());
    }
    catch (const std::exception &error) {
        throw std::runtime_error("text model '" + model + "': " + error.what());
    }
TextGgmlModel::~TextGgmlModel() = default;

int TextGgmlModel::PoolSlotCount() const {
    return static_cast<int>(impl_->executors.size());
}

size_t TextGgmlModel::ReleaseMappedPages() const {
    return impl_->weights.ReleasePages(reinterpret_cast<const float *>(impl_->weights.Data()), impl_->weights.Size());
}

int TextGgmlModel::ExecutionThreadCount() const {
    return impl_->executionThreads.load();
}

int TextGgmlModel::PeakExecutionThreadCount() const {
    return impl_->peakThreads.load();
}

size_t TextGgmlModel::CompileCount() const {
    size_t count = 0;
    for (const auto &executor : impl_->executors) count += executor->CompileCount();
    return count;
}

struct TextGgmlModel::PendingBatch::State {
    std::list<std::shared_ptr<Impl::Job>> jobs;
    std::vector<std::future<std::vector<float>>> results;
    void Cancel() noexcept {
        for (const auto &job : jobs) job->cancelled.store(true, std::memory_order_release);
    }
};

TextGgmlModel::PendingBatch::PendingBatch(std::unique_ptr<State> state) : state_(std::move(state)) {}
TextGgmlModel::PendingBatch::PendingBatch(PendingBatch &&other) noexcept = default;
TextGgmlModel::PendingBatch &TextGgmlModel::PendingBatch::operator=(PendingBatch &&other) noexcept {
    if (this != &other) {
        if (state_) state_->Cancel();
        state_ = std::move(other.state_);
    }
    return *this;
}
TextGgmlModel::PendingBatch::~PendingBatch() {
    if (state_) state_->Cancel();
}

std::vector<float> TextGgmlModel::PendingBatch::Get() {
    if (!state_) throw std::logic_error("Text model batch result was already consumed");
    const auto state = std::move(state_);
    std::vector<float> logits;
    try {
        for (auto &result : state->results) {
            while (result.wait_for(std::chrono::milliseconds(25)) != std::future_status::ready) TextInterruptScope::Check();
            const auto part = result.get();
            logits.insert(logits.end(), part.begin(), part.end());
        }
        TextInterruptScope::Check();
    } catch (...) {
        // Parts already running finish on their own copies; the others never start.
        state->Cancel();
        throw;
    }
    return logits;
}

std::vector<float> TextGgmlModel::RunBatch(const std::vector<int64_t> &ids, const std::vector<size_t> &lengths,
                                        size_t tokens, bool tokenTypes, const TextOutputSpec &output,
                                        const std::vector<int64_t> *segmentIds, bool coalesce) {
    return SubmitBatch(ids, lengths, tokens, tokenTypes, output, segmentIds, coalesce).Get();
}

TextGgmlModel::PendingBatch TextGgmlModel::SubmitBatch(const std::vector<int64_t> &ids, const std::vector<size_t> &lengths,
                                        size_t tokens, bool tokenTypes, const TextOutputSpec &output,
                                        const std::vector<int64_t> *segmentIds, bool coalesce) {
    using namespace ::anofox::ggml_adapter;
    TextInterruptScope::Check();
    const size_t batch = lengths.size();
    OutputElements(output, batch, tokens);
    if (batch == 0 || batch > 32 || tokens == 0 || tokens > impl_->maxTokens || tokens > SIZE_MAX / batch ||
        ids.size() != batch * tokens) {
        throw std::runtime_error("Invalid ggml text model batch dimensions");
    }
    for (auto length : lengths) {
        if (length == 0 || length > tokens) throw std::runtime_error("Invalid ggml text model sequence length");
    }
    const auto outputSpec = std::make_shared<const TextOutputSpec>(output);
    if (segmentIds && (!tokenTypes || segmentIds->size() != ids.size() ||
        !std::all_of(segmentIds->begin(), segmentIds->end(), [](int64_t id) { return id >= 0 && id < (1 << 24); }))) {
        throw std::runtime_error("Invalid text model segment IDs");
    }
    // Executors and their budget are fixed at construction, independent of callers.
    auto state = std::make_unique<PendingBatch::State>();
    std::list<std::shared_ptr<Impl::Job>> submitted;
    const auto limit = impl_->BatchLimit(tokens);
    for (size_t row = 0; row < batch; row += limit) {
        const auto end = (std::min)(batch, row + limit);
        auto job = std::make_shared<Impl::Job>(outputSpec);
        job->ids.assign(ids.begin() + row * tokens, ids.begin() + end * tokens);
        job->lengths.assign(lengths.begin() + row, lengths.begin() + end);
        if (segmentIds) job->segments.assign(segmentIds->begin() + row * tokens, segmentIds->begin() + end * tokens);
        job->tokens = tokens;
        job->tokenTypes = tokenTypes;
        job->coalesce = coalesce;
        state->results.push_back(job->promise.get_future());
        state->jobs.push_back(job);
        submitted.push_back(std::move(job));
    }
    PendingBatch pending(std::move(state));
    {
        std::lock_guard<std::mutex> lock(impl_->queueMutex);
        // All potentially throwing allocations precede publication of any job.
        impl_->queue.splice(impl_->queue.end(), submitted);
    }
    impl_->queueChanged.notify_all();
    return pending;
}

std::map<std::string, std::vector<float>> TextGgmlModel::RunIntBatch(
    const std::map<std::string, TextIntInput> &intInputs,
    const std::vector<std::string> &outputNames,
    bool trimAfterRun) {
    TextInterruptScope::Check();
    if (intInputs.empty() || outputNames.empty()) {
        throw std::runtime_error("Invalid ggml text int-input batch specification");
    }
    auto job = std::make_shared<Impl::Job>();
    job->intInputs = intInputs;
    job->outputNames = outputNames;
    job->trimAfterRun = trimAfterRun;
    auto future = job->intPromise.get_future();
    {
        std::lock_guard<std::mutex> lock(impl_->queueMutex);
        impl_->queue.push_back(std::move(job));
    }
    impl_->queueChanged.notify_all();
    auto result = future.get();
    TextInterruptScope::Check();
    return result;
}

} // namespace anofox
} // namespace duckdb
