#include "anofox_postal.hpp"
#include "anofox_postal_path.hpp"
#include "anofox_tabular_banner.hpp"

#if HAVE_LIBPOSTAL

#include "anofox_function_alias.hpp"
#include "telemetry.hpp"
#include "duckdb/common/exception.hpp"
#include "duckdb/common/file_system.hpp"
#include "duckdb/common/types/string_type.hpp"
#include "duckdb/common/types/value.hpp"
#include "duckdb/common/types/vector.hpp"
#include "duckdb/function/scalar_function.hpp"
#include "duckdb/function/table_function.hpp"
#include "duckdb/main/client_context.hpp"
#include "duckdb/main/config.hpp"
#include "duckdb/parser/parsed_data/create_scalar_function_info.hpp"

#include "anofox_raii.hpp"
#include "anofox_curl_ca.hpp"
#include "anofox_trace.hpp"
#include "duckdb/common/string_util.hpp"
#include "anofox_duckdb_vectors.hpp"
#include "duckdb_compat.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <curl/curl.h>
#include <filesystem>
#include <libpostal/libpostal.h>
#include <memory>
#include <mutex>
#include <openssl/evp.h>
#include <random>
#include <spawn.h>
#include <string>
#include <string_view>
#include <sys/wait.h>
#include <system_error>
#include <thread>
#include <unistd.h>
#include <unordered_map>
#include <vector>

namespace duckdb {
namespace anofox {
namespace postal {

namespace {
//! The official v1.1.0 bucket, the source the asset sizes and digests below belong to
constexpr const char *DEFAULT_POSTAL_BASE_URL = "https://public-read-libpostal-data.s3.amazonaws.com/v1.1.0/";
//! Where the archives are downloaded from. A build that points this at another
//! mirror or data version is not held to the digests of the official archives.
constexpr const char *POSTAL_BASE_URL = DEFAULT_POSTAL_BASE_URL;

struct PostalAssetSpec {
	const char *filename;
	uint64_t expected_size;
	//! Lowercase hexadecimal SHA-256 of the archive
	const char *expected_sha256;
};
constexpr PostalAssetSpec POSTAL_ASSET_SPECS[] = {
    {"language_classifier.tar.gz", 50334317ULL, "16a6ecb6d37e7e25d8fe514255666852ab9dbd4d9cc762f64cf1e15b4369a277"},
    {"libpostal_data.tar.gz", 10068247ULL, "f107e5139831cbac79d66ca231d7a2e2f657401e9149da81ab87bb8f7cfb32f9"},
    {"parser.tar.gz", 1266222802ULL, "b3998c291f4373f46ec5cf6fd9ffd1a225cfbf58e714ec45c17d950a687ea1a6"},
};
//! Written last into a downloaded data directory, before it is renamed into place
constexpr const char *POSTAL_COMPLETE_MARKER = ".anofox_postal_v1.1.0.complete";
//! Largest archive accepted; the real ones are well below
constexpr uint64_t POSTAL_MAX_ARCHIVE_BYTES = 2ULL * 1024ULL * 1024ULL * 1024ULL;

//! Per-call tracing: `make_message` runs only when debug messages are logged
template <class Fn>
inline void PostalDebugTrace(Fn &&make_message) {
	if (AnofoxTraceConfig::Get().ShouldLog(AnofoxLogLevel::Debug)) {
		AnofoxTrace(AnofoxLogLevel::Debug, make_message());
	}
}

static void ThrowIfQueryInterrupted(ClientContext &context) {
	if (context.IsInterrupted()) {
		throw InterruptException();
	}
}

struct TransferState {
	FILE *file;
	uint64_t limit;
	uint64_t written;
	bool oversized;
};

// Callback for libcurl to write data to file. The limit is enforced here as well:
// CURLOPT_MAXFILESIZE_LARGE only sees a size the server announces.
static size_t WriteDataToFile(void *ptr, size_t size, size_t nmemb, void *opaque) {
	auto &state = *static_cast<TransferState *>(opaque);
	if (size != 0 && nmemb > SIZE_MAX / size) {
		return 0;
	}
	const size_t bytes = size * nmemb;
	if (bytes > state.limit - state.written) {
		state.oversized = true;
		return 0;
	}
	const size_t written = fwrite(ptr, 1, bytes, state.file);
	state.written += written;
	return written;
}

// Progress callback: a non-zero return value aborts the transfer
static int AbortTransferWhenInterrupted(void *opaque, curl_off_t, curl_off_t, curl_off_t, curl_off_t) {
	return static_cast<ClientContext *>(opaque)->IsInterrupted() ? 1 : 0;
}

// RAII deleters so FILE* / CURL* are released on every exit path.
struct FileCloser {
	void operator()(FILE *file) const {
		if (file) {
			fclose(file);
		}
	}
};
struct CurlEasyCleanup {
	void operator()(CURL *curl) const {
		if (curl) {
			curl_easy_cleanup(curl);
		}
	}
};

//! Initializes libcurl's global state exactly once for the process lifetime.
//! curl_global_init/curl_global_cleanup are not reference counted in a way
//! that is safe to pair per call when other libraries use curl, so the state
//! lives until process exit.
static void EnsureCurlGlobalInit() {
	struct CurlGlobalState {
		CurlGlobalState() {
			curl_global_init(CURL_GLOBAL_DEFAULT);
		}
		~CurlGlobalState() {
			curl_global_cleanup();
		}
	};
	static CurlGlobalState curl_global_state;
	(void)curl_global_state;
}

//! Defense in depth: paths are passed as discrete argv entries (no shell),
//! but reject control characters and quotes anyway so a hostile setting can
//! never smuggle anything resembling shell metacharacters into a child process.
static void ValidateExtractionPath(const std::string &path) {
	for (const unsigned char character : path) {
		if (character < 0x20 || character == 0x7f || character == '"' || character == '\'' || character == '`') {
			throw InvalidInputException(
			    "Postal data path contains forbidden control or quote characters: '%s'", path);
		}
	}
}

//! Extracts a gzipped tarball by spawning `tar` directly with an argv vector.
//! No shell is involved, so the paths are never re-interpreted. The child gets a
//! fixed environment: variables such as TAR_OPTIONS, GZIP or LD_PRELOAD of the
//! host process do not reach tar or the gzip it starts.
static void ExtractTarball(const std::string &archive_path, const std::string &target_dir) {
	ValidateExtractionPath(archive_path);
	ValidateExtractionPath(target_dir);

	// --no-same-owner: a root process must not hand the files to the archive's user ids
	std::vector<std::string> arguments = {"tar", "--no-same-owner", "-xzf", archive_path, "-C", target_dir};
	std::vector<char *> argv;
	argv.reserve(arguments.size() + 1);
	for (auto &argument : arguments) {
		argv.push_back(const_cast<char *>(argument.c_str()));
	}
	argv.push_back(nullptr);

	char path_env[] = "PATH=/usr/bin:/bin";
	char *clean_env[] = {path_env, nullptr};

	pid_t pid = -1;
	const int spawn_result = posix_spawnp(&pid, "tar", nullptr, nullptr, argv.data(), clean_env);
	if (spawn_result != 0) {
		throw IOException("Failed to launch tar for '" + archive_path + "': " + std::strerror(spawn_result));
	}

	int status = 0;
	pid_t waited;
	do {
		waited = waitpid(pid, &status, 0);
	} while (waited == -1 && errno == EINTR);
	if (waited == -1) {
		throw IOException("Failed to wait for tar extracting '" + archive_path + "': " + std::strerror(errno));
	}
	if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
		throw IOException("tar failed to extract '" + archive_path + "' into '" + target_dir + "'");
	}
}
//! A data directory is complete when the language classifier and the address
//! parser model are present and not empty (what postal_status() reports as
//! data_present). The marker file is not required: directories staged by hand or
//! filled by an older version have none, and a download only becomes visible
//! under this name once it is complete.
static bool IsPostalDataComplete(FileSystem &fs, const std::string &dir) {
	if (!fs.DirectoryExists(dir)) {
		return false;
	}
	for (const char *name : {POSTAL_CLASSIFIER_FILE, POSTAL_PARSER_FILE}) {
		std::error_code ec;
		const auto size = std::filesystem::file_size(fs.JoinPath(dir, name), ec);
		if (ec || size == 0) {
			return false;
		}
	}
	return true;
}

//! Removes a directory tree on scope exit unless it was disarmed
class DirectoryCleanup {
public:
	explicit DirectoryCleanup(std::string path_p) : path(std::move(path_p)) {
	}
	~DirectoryCleanup() {
		if (armed) {
			std::error_code ec;
			std::filesystem::remove_all(path, ec);
		}
	}
	DirectoryCleanup(const DirectoryCleanup &) = delete;
	DirectoryCleanup &operator=(const DirectoryCleanup &) = delete;

	void Disarm() {
		armed = false;
	}

private:
	std::string path;
	bool armed = true;
};

//! The first entry of `dir` that is not part of the libpostal data set or a
//! leftover of an interrupted download; empty when there is none. Publishing
//! replaces the directory as a whole, so it must not hold anything else.
static std::string FindForeignEntry(const std::string &dir) {
	static const std::vector<std::string> KNOWN_ENTRIES = {
	    "address_expansions", "address_parser", "language_classifier", "numex", "transliteration", "geodb",
	    "data_version", "base_data_file_version", "parser_model_file_version",
	    "language_classifier_model_file_version", POSTAL_COMPLETE_MARKER};
	std::error_code ec;
	for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
		const auto name = it->path().filename().string();
		const bool known = std::find(KNOWN_ENTRIES.begin(), KNOWN_ENTRIES.end(), name) != KNOWN_ENTRIES.end() ||
		                   std::any_of(std::begin(POSTAL_ASSET_SPECS), std::end(POSTAL_ASSET_SPECS),
		                               [&name](const PostalAssetSpec &spec) { return name == spec.filename; }) ||
		                   StringUtil::StartsWith(name, "last_updated");
		if (!known) {
			return name;
		}
	}
	return "";
}

static void RequireReplaceableDirectory(const std::string &dir) {
	const auto foreign = FindForeignEntry(dir);
	if (!foreign.empty()) {
		AnofoxTrace(AnofoxLogLevel::Error, "Postal data directory '" + dir + "' holds other files: " + foreign);
		throw IOException("Cannot download the libpostal data into '" + dir + "': the directory holds other files ('" +
		                  foreign + "'). SET anofox_tab_postal_data_path to a new or empty directory");
	}
}

//! Restricts the transfer to HTTPS, including redirects, and bounds it. False
//! when libcurl does not accept a restriction; the download must not start then.
static bool ConfigureSecureTransfer(CURL *curl) {
	// The options are enum values, so their presence follows from the version (7.85.0)
#if LIBCURL_VERSION_NUM >= 0x075500
	const bool https_only = curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https") == CURLE_OK &&
	                        curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https") == CURLE_OK;
#else
	const bool https_only =
	    curl_easy_setopt(curl, CURLOPT_PROTOCOLS, static_cast<long>(CURLPROTO_HTTPS)) == CURLE_OK &&
	    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, static_cast<long>(CURLPROTO_HTTPS)) == CURLE_OK;
#endif
	return https_only && curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L) == CURLE_OK &&
	       curl_easy_setopt(curl, CURLOPT_MAXFILESIZE_LARGE, static_cast<curl_off_t>(POSTAL_MAX_ARCHIVE_BYTES)) ==
	           CURLE_OK &&
	       curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L) == CURLE_OK && // Verify SSL certificates
	       curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L) == CURLE_OK;   // Verify hostname matches cert
}

//! Waits before a retry; Ctrl-C ends the wait
static void InterruptibleSleep(ClientContext &context, std::chrono::milliseconds duration) {
	const auto deadline = std::chrono::steady_clock::now() + duration;
	while (std::chrono::steady_clock::now() < deadline) {
		ThrowIfQueryInterrupted(context);
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
	}
	ThrowIfQueryInterrupted(context);
}

//! Downloads one archive to `destination`, retrying failed transfers
static void DownloadPostalAsset(ClientContext &context, const std::string &asset, const std::string &destination) {
	const auto url = std::string(POSTAL_BASE_URL) + asset;
	const int max_retries = 5;
	std::string last_error;

	for (int attempt = 1; attempt <= max_retries; attempt++) {
		ThrowIfQueryInterrupted(context);
		if (attempt > 1) {
			AnofoxTrace(AnofoxLogLevel::Info,
			            "Postal retrying download attempt " + std::to_string(attempt) + "/" + std::to_string(max_retries));
		} else {
			AnofoxTrace(AnofoxLogLevel::Info, "Postal downloading " + asset + " from " + url);
		}

		// Open file for writing (RAII-managed)
		std::unique_ptr<FILE, FileCloser> file(fopen(destination.c_str(), "wb"));
		if (!file) {
			AnofoxTrace(AnofoxLogLevel::Error, "Postal failed to open file for writing: " + destination);
			throw IOException("Failed to open file for writing: " + destination);
		}

		// Initialize curl handle (RAII-managed)
		std::unique_ptr<CURL, CurlEasyCleanup> curl(curl_easy_init());
		if (!curl) {
			AnofoxTrace(AnofoxLogLevel::Error, "Postal failed to initialize curl");
			throw IOException("Failed to initialize libcurl");
		}

		TransferState transfer {file.get(), POSTAL_MAX_ARCHIVE_BYTES, 0, false};
		if (!ConfigureSecureTransfer(curl.get())) {
			AnofoxTrace(AnofoxLogLevel::Error, "Postal could not restrict the download to HTTPS");
			throw IOException("Cannot configure a secure download of '" + asset + "'");
		}
		curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
		curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, WriteDataToFile);
		curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, &transfer);
		curl_easy_setopt(curl.get(), CURLOPT_NOPROGRESS, 0L); // Enables the progress callback
		curl_easy_setopt(curl.get(), CURLOPT_XFERINFOFUNCTION, AbortTransferWhenInterrupted);
		curl_easy_setopt(curl.get(), CURLOPT_XFERINFODATA, &context);
		curl_easy_setopt(curl.get(), CURLOPT_FOLLOWLOCATION, 1L);    // Follow redirects
		curl_easy_setopt(curl.get(), CURLOPT_CONNECTTIMEOUT, 15L);   // 15s connection timeout
		curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, 600L);         // 10 minute total timeout
		curl_easy_setopt(curl.get(), CURLOPT_LOW_SPEED_LIMIT, 10240L); // A transfer below 10 KiB/s ...
		curl_easy_setopt(curl.get(), CURLOPT_LOW_SPEED_TIME, 60L);     // ... for 60s has stalled
		curl_easy_setopt(curl.get(), CURLOPT_FAILONERROR, 1L);       // Fail on HTTP error codes
		curl_easy_setopt(curl.get(), CURLOPT_NOSIGNAL, 1L);          // No signals in a host process
		ConfigureCurlCaBundle(curl.get(), "postal"); // A CA bundle that exists on this system

		// Perform the download
		const CURLcode res = curl_easy_perform(curl.get());
		long http_code = 0;
		curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &http_code);
		curl.reset();
		ThrowIfQueryInterrupted(context);

		if (transfer.oversized || res == CURLE_FILESIZE_EXCEEDED) {
			AnofoxTrace(AnofoxLogLevel::Error, "Postal download of " + asset + " exceeds the size limit");
			throw IOException("Download of '" + asset + "' from " + url + " exceeds the maximum size of " +
			                  std::to_string(POSTAL_MAX_ARCHIVE_BYTES) + " bytes");
		}
		if (res == CURLE_OK) {
			if (fflush(file.get()) == 0 && ferror(file.get()) == 0 && fsync(fileno(file.get())) == 0) {
				AnofoxTrace(AnofoxLogLevel::Info, "Postal download complete for " + asset);
				return;
			}
			last_error = "cannot write '" + destination + "': " + std::strerror(errno);
		} else {
			last_error = std::string(curl_easy_strerror(res)) + " (HTTP " + std::to_string(http_code) + ")" +
			             CurlCaErrorHint(res);
		}
		file.reset();
		AnofoxTrace(AnofoxLogLevel::Warn,
		            "Postal download attempt " + std::to_string(attempt) + " failed: " + last_error);

		// Remove partially downloaded file
		std::error_code ec;
		std::filesystem::remove(destination, ec);

		if (attempt < max_retries) {
			// Exponential backoff: wait 2s, 4s, 8s, 16s between retry attempts
			const int wait_time = 1 << attempt; // 2^attempt
			AnofoxTrace(AnofoxLogLevel::Info, "Waiting " + std::to_string(wait_time) + "s before retry");
			InterruptibleSleep(context, std::chrono::seconds(wait_time));
		}
	}

	AnofoxTrace(AnofoxLogLevel::Error, "Postal download failed after " + std::to_string(max_retries) + " attempts");
	throw IOException("Failed to download '" + asset + "' from " + url + " after " + std::to_string(max_retries) +
	                  " attempts: " + last_error);
}

//! Lowercase hexadecimal SHA-256 of a file; Ctrl-C ends the read
static std::string Sha256OfFile(ClientContext &context, const std::string &path) {
	constexpr size_t CHUNK_BYTES = 64 * 1024;

	std::unique_ptr<FILE, FileCloser> file(fopen(path.c_str(), "rb"));
	if (!file) {
		throw IOException("Failed to open '" + path + "' for verification: " + std::strerror(errno));
	}
	std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> digest_context(EVP_MD_CTX_new(), &EVP_MD_CTX_free);
	if (!digest_context || EVP_DigestInit_ex(digest_context.get(), EVP_sha256(), nullptr) != 1) {
		throw IOException("Failed to initialize SHA-256 to verify '" + path + "'");
	}

	std::vector<unsigned char> buffer(CHUNK_BYTES);
	size_t bytes_read = 0;
	while ((bytes_read = fread(buffer.data(), 1, buffer.size(), file.get())) > 0) {
		ThrowIfQueryInterrupted(context);
		if (EVP_DigestUpdate(digest_context.get(), buffer.data(), bytes_read) != 1) {
			throw IOException("Failed to compute the SHA-256 of '" + path + "'");
		}
	}
	if (ferror(file.get()) != 0) {
		throw IOException("Failed to read '" + path + "' for verification");
	}

	unsigned char digest[EVP_MAX_MD_SIZE];
	unsigned int digest_size = 0;
	if (EVP_DigestFinal_ex(digest_context.get(), digest, &digest_size) != 1) {
		throw IOException("Failed to compute the SHA-256 of '" + path + "'");
	}
	static constexpr char HEX_DIGITS[] = "0123456789abcdef";
	std::string hex;
	hex.reserve(static_cast<size_t>(digest_size) * 2);
	for (unsigned int i = 0; i < digest_size; i++) {
		hex += HEX_DIGITS[digest[i] >> 4];
		hex += HEX_DIGITS[digest[i] & 0x0F];
	}
	return hex;
}

//! Checks a downloaded archive against its pinned size and SHA-256 before any of
//! it is unpacked. An archive that differs is deleted and raises an IOException.
static void VerifyPostalArchive(ClientContext &context, const std::string &archive_path, const PostalAssetSpec &spec) {
	auto reject = [&](const std::string &problem) {
		std::error_code remove_ec;
		std::filesystem::remove(archive_path, remove_ec);
		AnofoxTrace(AnofoxLogLevel::Error,
		            "Postal archive " + std::string(spec.filename) + " failed verification: " + problem);
		throw IOException("The downloaded libpostal archive '" + std::string(spec.filename) +
		                  "' failed verification and was deleted: " + problem);
	};

	std::error_code size_ec;
	const auto actual_size = std::filesystem::file_size(archive_path, size_ec);
	if (size_ec) {
		reject("cannot read its size: " + size_ec.message());
	}
	if (actual_size != spec.expected_size) {
		reject("expected " + std::to_string(spec.expected_size) + " bytes, got " + std::to_string(actual_size));
	}
	const auto actual_sha256 = Sha256OfFile(context, archive_path);
	if (actual_sha256 != spec.expected_sha256) {
		reject("expected SHA-256 " + std::string(spec.expected_sha256) + ", got " + actual_sha256);
	}
	AnofoxTrace(AnofoxLogLevel::Debug, "Postal archive " + std::string(spec.filename) + " verified");
}

static void WriteCompletionMarker(const std::string &path) {
	std::unique_ptr<FILE, FileCloser> file(fopen(path.c_str(), "wb"));
	if (!file || fputs("v1.1.0\n", file.get()) < 0 || fflush(file.get()) != 0 || fsync(fileno(file.get())) != 0) {
		throw IOException("Failed to write '" + path + "': " + std::strerror(errno));
	}
}

//! Renames the complete `staging_dir` to `target_dir`. Another process may do the
//! same at the same time; its complete copy is as good as ours. An empty or
//! incomplete target is moved aside first.
static void PublishPostalData(FileSystem &fs, const std::string &staging_dir, DirectoryCleanup &staging_cleanup,
                              const std::string &target_dir, const std::string &unique_suffix) {
	std::error_code ec;
	std::filesystem::rename(staging_dir, target_dir, ec);
	if (!ec) {
		staging_cleanup.Disarm();
		return;
	}
	if (IsPostalDataComplete(fs, target_dir)) {
		PostalDebugTrace([] { return "Postal data was published by another process"; });
		return;
	}

	RequireReplaceableDirectory(target_dir);
	const auto backup_dir = target_dir + ".incomplete." + unique_suffix;
	std::error_code backup_ec;
	std::filesystem::rename(target_dir, backup_dir, backup_ec);
	std::filesystem::rename(staging_dir, target_dir, ec);
	if (!ec) {
		staging_cleanup.Disarm();
	} else if (!IsPostalDataComplete(fs, target_dir)) {
		const auto message = ec.message();
		if (!backup_ec) {
			std::filesystem::rename(backup_dir, target_dir, ec);
		}
		AnofoxTrace(AnofoxLogLevel::Error, "Postal failed to publish the data to " + target_dir + ": " + message);
		throw IOException("Failed to move the downloaded libpostal data to '" + target_dir + "': " + message +
		                  ". The directory is replaced as a whole, so it cannot be a mount point");
	}
	if (!backup_ec) {
		std::filesystem::remove_all(backup_dir, ec);
	}
}
} // namespace

PostalManager &PostalManager::Instance() {
	static PostalManager instance;
	return instance;
}

PostalManager::PostalManager() : data_directory(DEFAULT_POSTAL_DIR) {
}

PostalManager::~PostalManager() {
	std::lock_guard<std::mutex> lock(postal_lock);
	TeardownInitializedStages();
}

void PostalManager::TeardownInitializedStages() {
	if (classifier_ready) {
		libpostal_teardown_language_classifier();
		classifier_ready = false;
	}
	if (parser_ready) {
		libpostal_teardown_parser();
		parser_ready = false;
	}
	if (core_ready) {
		libpostal_teardown();
		core_ready = false;
	}
	initialized.store(false, std::memory_order_release);
}

void PostalManager::EnsureInitialized(ClientContext &context) {
	if (!initialized.load(std::memory_order_acquire)) {
		PostalDebugTrace([] { return "Postal EnsureInitialized triggered"; });
		std::lock_guard<std::mutex> lock(init_lock);
		if (!initialized.load(std::memory_order_acquire)) {
			Initialize(context);
		}
	}
	if (!initialized.load(std::memory_order_acquire)) {
		AnofoxTrace(AnofoxLogLevel::Error, "Postal initialization failed");
		throw IOException("Failed to initialize libpostal. Use anofox_tab_postal_load_data() to download assets.");
	}
	PostalDebugTrace([] { return "Postal already initialized"; });
}

bool PostalManager::TryParseAvailable(ClientContext &context, const std::string &input,
                                      std::map<std::string, std::vector<std::string>> &parts) {
    // Once initialized, matching threads do not contend for init_lock per row
    if (!initialized.load(std::memory_order_acquire)) {
        std::lock_guard<std::mutex> lock(init_lock);
        if (!initialized.load(std::memory_order_acquire)) {
            if (!GetStatusInternal(context).data_present) {
                PostalDebugTrace([] { return "postal: matching abstains; local data unavailable"; });
                return false;
            }
            Initialize(context, false);
        }
    }
    parts.clear();
    ParseAddress(input, [&](char **labels, char **values, size_t count) {
        for (size_t i = 0; i < count; ++i) parts[labels[i]].emplace_back(values[i]);
    });
    return true;
}

void PostalManager::SetDataDirectory(const std::string &path) {
	std::lock_guard<std::mutex> lock(init_lock);
	if (initialized.load()) {
		throw InvalidInputException("Cannot change postal data directory after initialization");
	}
	data_directory = path.empty() ? DEFAULT_POSTAL_DIR : path;
	AnofoxTrace(AnofoxLogLevel::Debug,
           "Postal data directory set to " + data_directory);
}

void PostalManager::SetAutoDownload(bool enabled) {
	auto_download.store(enabled);
	AnofoxTrace(AnofoxLogLevel::Debug, std::string("Postal auto download ") + (enabled ? "enabled" : "disabled"));
}

std::string PostalManager::GetDataDirectory() const {
	std::lock_guard<std::mutex> lock(init_lock);
	return data_directory;
}

void PostalManager::ParseAddress(const std::string &input,
                                 const std::function<void(char **labels, char **values, size_t count)> &visit) {
	// RAII (issue #60): the response is destroyed even if building the result
	// strings throws.
	struct ParserResponseDestroy {
		void operator()(libpostal_address_parser_response_t *response) const {
			libpostal_address_parser_response_destroy(response);
		}
	};
	UniqueHandle<libpostal_address_parser_response_t *, ParserResponseDestroy, nullptr> parsed;
	{
		// Only the parse uses shared libpostal state; the response is ours
		std::lock_guard<std::mutex> lock(postal_lock);
		libpostal_address_parser_options_t options = libpostal_get_address_parser_default_options();
		parsed.Reset(libpostal_parse_address(const_cast<char *>(input.c_str()), options));
	}
	if (!parsed) {
		AnofoxTrace(AnofoxLogLevel::Warn, "Postal parse failed");
		throw IOException("libpostal_parse_address failed");
	}
	if (AnofoxTraceConfig::Get().ShouldLog(AnofoxLogLevel::Debug)) {
		AnofoxTrace(AnofoxLogLevel::Debug,
		            "Postal parsed address components=" + std::to_string(parsed.Get()->num_components) + " ");
	}
	visit(parsed.Get()->labels, parsed.Get()->components, parsed.Get()->num_components);
}

void PostalManager::ExpandAddress(const std::string &input,
                                  const std::function<void(char **expansions, size_t count)> &visit) {
	// RAII (issue #60): the expansion array destroy call needs the element
	// count, so a small dedicated guard owns both.
	struct ExpansionArrayGuard {
		char **expansions = nullptr;
		size_t count = 0;
		~ExpansionArrayGuard() {
			if (expansions) {
				libpostal_expansion_array_destroy(expansions, count);
			}
		}
		ExpansionArrayGuard() = default;
		ExpansionArrayGuard(const ExpansionArrayGuard &) = delete;
		ExpansionArrayGuard &operator=(const ExpansionArrayGuard &) = delete;
	};
	ExpansionArrayGuard guard;
	{
		// Only the expansion uses shared libpostal state; the array is ours
		std::lock_guard<std::mutex> lock(postal_lock);
		libpostal_normalize_options_t options = libpostal_get_default_options();
		guard.expansions = libpostal_expand_address(const_cast<char *>(input.c_str()), options, &guard.count);
	}
	if (!guard.expansions) {
		AnofoxTrace(AnofoxLogLevel::Warn, "Postal expand failed");
		throw IOException("libpostal_expand_address failed");
	}
	if (AnofoxTraceConfig::Get().ShouldLog(AnofoxLogLevel::Debug)) {
		AnofoxTrace(AnofoxLogLevel::Debug,
		            "Postal expand generated " + std::to_string(guard.count) + " variants");
	}
	visit(guard.expansions, guard.count);
}

void PostalManager::LoadData(ClientContext &context) {
	// Serialize with initialization and concurrent load calls so parallel
	// downloads cannot clobber each other's files.
	std::lock_guard<std::mutex> lock(init_lock);
	LoadDataInternal(context);
}

std::string PostalManager::ResolveDataDirectory(ClientContext &context) const {
	auto &fs = FileSystem::GetFileSystem(context);
	auto is_complete = [&fs](const std::string &dir) { return IsPostalDataComplete(fs, dir); };
	// ExpandPath("~") yields the home directory DuckDB uses (the home_directory
	// setting, else HOME / USERPROFILE); empty means none is known.
	const bool home_known = !fs.ExpandPath("~").empty();
	auto resolved = ResolvePostalDataDirectory(
	    data_directory, [&fs](const std::string &path) { return fs.ExpandPath(path); }, home_known, is_complete);
	if (resolved.legacy_fallback && !legacy_notice_logged.exchange(true)) {
		AnofoxTrace(AnofoxLogLevel::Info,
		            "Postal using the libpostal data in '" + resolved.path +
		                "' (relative to the working directory). The default data path is now home-based ('" +
		                DEFAULT_POSTAL_DIR + "'); move the data there or SET anofox_tab_postal_data_path to keep it.");
	}
	if (resolved.no_home_directory && !no_home_notice_logged.exchange(true)) {
		AnofoxTrace(AnofoxLogLevel::Warn, "Postal found no home directory to expand '" + std::string(DEFAULT_POSTAL_DIR) +
		                                      "'; using '" + resolved.path + "' relative to the working directory");
	}
	AnofoxTrace(AnofoxLogLevel::Debug, "Postal data directory resolved to " + resolved.path);
	return resolved.path;
}

void PostalManager::LoadDataInternal(ClientContext &context) {
	if (GetStatusInternal(context).data_present) {
		return;
	}
	// Fails closed: a setting that cannot be read counts as "no external access"
	Value external_access;
	if (!duckdb_compat::TryGetContextSetting(context, "enable_external_access", external_access) ||
	    external_access.IsNull() || !BooleanValue::Get(external_access)) {
		AnofoxTrace(AnofoxLogLevel::Warn, "Postal data download refused: enable_external_access is false");
		throw PermissionException(
		    "postal data download: enable_external_access is false (pre-stage libpostal data and SET "
		    "anofox_tab_postal_data_path, or SET anofox_tab_postal_auto_download = false)");
	}
	ThrowIfQueryInterrupted(context);

	auto &fs = FileSystem::GetFileSystem(context);
	auto target_dir = ResolveDataDirectory(context);
	while (target_dir.size() > 1 && target_dir.back() == '/') {
		target_dir.pop_back();
	}
	std::error_code ec;
	if (std::filesystem::is_symlink(target_dir, ec)) {
		// Replace the directory a link points to, not the link
		const auto linked_dir = std::filesystem::canonical(target_dir, ec);
		if (!ec) {
			target_dir = linked_dir.string();
		}
	}
	RequireReplaceableDirectory(target_dir);

	const auto parent_dir = std::filesystem::path(target_dir).parent_path().string();
	if (!parent_dir.empty() && !fs.DirectoryExists(parent_dir)) {
		fs.CreateDirectoriesRecursive(parent_dir);
	}

	// Everything is downloaded and extracted next to the data directory (same file
	// system, so the final rename is atomic) under a name no other process uses.
	const auto unique_suffix = std::to_string(getpid()) + "." + std::to_string(std::random_device {}()) + "." +
	                           std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
	const auto staging_dir = target_dir + ".staging." + unique_suffix;
	if (!std::filesystem::create_directory(staging_dir, ec)) {
		AnofoxTrace(AnofoxLogLevel::Error, "Postal failed to create " + staging_dir + ": " + ec.message());
		throw IOException("Failed to create the download directory '" + staging_dir + "': " + ec.message() +
		                  ". The directory that holds anofox_tab_postal_data_path must be writable");
	}
	DirectoryCleanup staging_cleanup(staging_dir);

	// Initialize libcurl global state once per process (RAII, process lifetime)
	EnsureCurlGlobalInit();

	// The digests are those of the official archives, so they are enforced exactly
	// when the archives come from there; a build with another POSTAL_BASE_URL
	// serves other files and must bring its own specs to be verified.
	const bool verify_archives = std::strcmp(POSTAL_BASE_URL, DEFAULT_POSTAL_BASE_URL) == 0;
	for (const auto &spec : POSTAL_ASSET_SPECS) {
		const std::string asset = spec.filename;
		const auto archive = fs.JoinPath(staging_dir, "." + asset + "." + unique_suffix + ".tmp");
		DownloadPostalAsset(context, asset, archive);
		if (verify_archives) {
			VerifyPostalArchive(context, archive, spec);
		}

		// Extract the tarball without involving a shell
		AnofoxTrace(AnofoxLogLevel::Debug, "Postal extracting " + asset);
		try {
			ExtractTarball(archive, staging_dir);
		} catch (const std::exception &) {
			AnofoxTrace(AnofoxLogLevel::Error, "Postal extract failed for " + archive);
			throw;
		}
		std::filesystem::remove(archive, ec);
		ThrowIfQueryInterrupted(context);
	}

	if (!IsPostalDataComplete(fs, staging_dir)) {
		AnofoxTrace(AnofoxLogLevel::Error, "Postal archives did not contain the expected data files");
		throw IOException("The downloaded libpostal archives do not contain the language classifier and parser data");
	}
	WriteCompletionMarker(fs.JoinPath(staging_dir, POSTAL_COMPLETE_MARKER));
	PublishPostalData(fs, staging_dir, staging_cleanup, target_dir, unique_suffix);

	AnofoxTrace(AnofoxLogLevel::Info, "Postal data download complete");
}

PostalStatus PostalManager::GetStatus(ClientContext &context) {
	std::lock_guard<std::mutex> lock(init_lock);
	return GetStatusInternal(context);
}

PostalStatus PostalManager::GetStatusInternal(ClientContext &context) const {
	PostalStatus status;
	status.initialized = initialized.load();
	auto &fs = FileSystem::GetFileSystem(context);
	status.data_dir = ResolveDataDirectory(context);
	status.data_present = IsPostalDataComplete(fs, status.data_dir);
	return status;
}

void PostalManager::Initialize(ClientContext &context, bool allow_download) {
	// Caller holds init_lock.
	auto status = GetStatusInternal(context);
	if (!status.data_present && (!allow_download || !auto_download.load())) {
		AnofoxTrace(AnofoxLogLevel::Info,
		            "Postal data not found in '" + status.data_dir + "' and auto download is off; not downloading");
		throw IOException("libpostal data not downloaded: anofox_tab_postal_auto_download is false and '" +
		                  status.data_dir +
		                  "' holds no libpostal data. SET anofox_tab_postal_auto_download = true to download it on "
		                  "first use, or call postal_load_data() to download it now (about 500 MB), or SET "
		                  "anofox_tab_postal_data_path to a directory that holds the data");
	}
	if (!status.data_present) {
		AnofoxTrace(AnofoxLogLevel::Info,
		           "Libpostal data not found in '" + status.data_dir + "', downloading automatically...");
		LoadDataInternal(context);
		status = GetStatusInternal(context); // Refresh status after download
		if (!status.data_present) {
			AnofoxTrace(AnofoxLogLevel::Error, "Postal data download failed");
			throw IOException("Failed to download libpostal data to '" + status.data_dir + "'");
		}
	}

	// Initialization holds init_lock first; parsing never acquires init_lock.
	std::lock_guard<std::mutex> lock(postal_lock);
	auto data_dir = status.data_dir;
	auto data_dir_c = const_cast<char *>(data_dir.c_str());
	try {
		// Each stage flag is set as soon as the first setup call of that stage
		// succeeds, so a failure mid-stage still rolls the stage back.
		if (!libpostal_setup_datadir(data_dir_c)) {
			AnofoxTrace(AnofoxLogLevel::Error, "Postal setup core failed path=" + data_dir);
			throw IOException("Failed to initialize libpostal core data in '" + data_dir + "'");
		}
		core_ready = true;
		if (!libpostal_setup()) {
			AnofoxTrace(AnofoxLogLevel::Error, "Postal setup core failed path=" + data_dir);
			throw IOException("Failed to initialize libpostal core data in '" + data_dir + "'");
		}
		if (!libpostal_setup_parser_datadir(data_dir_c)) {
			AnofoxTrace(AnofoxLogLevel::Error, "Postal setup parser failed path=" + data_dir);
			throw IOException("Failed to initialize libpostal parser data in '" + data_dir + "'");
		}
		parser_ready = true;
		if (!libpostal_setup_parser()) {
			AnofoxTrace(AnofoxLogLevel::Error, "Postal setup parser failed path=" + data_dir);
			throw IOException("Failed to initialize libpostal parser data in '" + data_dir + "'");
		}
		if (!libpostal_setup_language_classifier_datadir(data_dir_c)) {
			AnofoxTrace(AnofoxLogLevel::Error, "Postal setup language classifier failed path=" + data_dir);
			throw IOException("Failed to initialize libpostal language classifier data in '" + data_dir + "'");
		}
		classifier_ready = true;
		if (!libpostal_setup_language_classifier()) {
			AnofoxTrace(AnofoxLogLevel::Error, "Postal setup language classifier failed path=" + data_dir);
			throw IOException("Failed to initialize libpostal language classifier data in '" + data_dir + "'");
		}
	} catch (...) {
		// Roll back exactly the stages that completed so a later retry starts clean.
		TeardownInitializedStages();
		throw;
	}
	initialized.store(true, std::memory_order_release);
	AnofoxTrace(AnofoxLogLevel::Info, "Postal initialization complete");
}

} // namespace postal
} // namespace anofox
} // namespace duckdb

namespace duckdb {
namespace anofox {

using postal::PostalManager;
using postal::PostalStatus;

namespace {

static void SetPostalDataPathOption(ClientContext &, SetScope, Value &parameter) {
    if (parameter.IsNull()) {
        throw InvalidInputException("anofox_tab_postal_data_path cannot be NULL");
    }
    PostalManager::Instance().SetDataDirectory(parameter.ToString());
}

static void SetPostalAutoDownloadOption(ClientContext &, SetScope, Value &parameter) {
    if (parameter.IsNull()) {
        throw InvalidInputException("anofox_tab_postal_auto_download cannot be NULL");
    }
    PostalManager::Instance().SetAutoDownload(BooleanValue::Get(parameter));
}

void PostalParseAddressFunction(DataChunk &args, ExpressionState &state, Vector &result) {
	auto &context = state.GetContext();
	auto &manager = PostalManager::Instance();

	auto &input = args.data[0];
	UnifiedVectorFormat input_data;
	input.ToUnifiedFormat(args.size(), input_data);
	auto inputs = UnifiedVectorFormat::GetData<string_t>(input_data);

	result.SetVectorType(VectorType::FLAT_VECTOR);
	auto &children = StructVector::GetEntries(result);

	// The recognized component labels in struct-child order. Child data
	// pointers are hoisted out of the row loop (struct children are pre-sized,
	// so the pointers stay valid for the whole chunk).
	static constexpr const char *COMPONENT_LABELS[] = {"house_number", "road",     "city",
	                                                   "state",        "postcode", "country"};
	constexpr idx_t COMPONENT_COUNT = 6;
	string_t *child_data[COMPONENT_COUNT];
	for (idx_t c = 0; c < COMPONENT_COUNT; c++) {
		child_data[c] = duckdb_compat::FlatData<string_t>(anofox::VectorRef(children[c]));
	}

	// Initialize libpostal lazily on the first non-NULL row so NULL-only
	// queries never require the data bundle.
	bool initialization_checked = false;

	// Address columns repeat values: each distinct address of the chunk is parsed
	// once, a later row copies the result of the first one. The keys point into
	// the input vector; present_of_row[r] says which components row r has.
	std::unordered_map<std::string_view, idx_t> seen;
	std::vector<std::array<bool, COMPONENT_COUNT>> present_of_row(args.size());

	for (idx_t i = 0; i < args.size(); i++) {
		auto idx = input_data.sel->get_index(i);

		if (!input_data.validity.RowIsValid(idx)) {
			// NULL input yields a NULL struct (parent validity; children follow).
			FlatVector::SetNull(result, i, true);
			continue;
		}

		if (!initialization_checked) {
			manager.EnsureInitialized(context);
			initialization_checked = true;
		}

		for (auto &child : children) {
			FlatVector::SetNull(anofox::VectorRef(child), i, true);
		}

		const auto first_seen =
		    seen.emplace(std::string_view(inputs[idx].GetData(), inputs[idx].GetSize()), i);
		if (!first_seen.second) {
			// The strings live in the heap of the same child vector, so sharing them is safe
			const idx_t prev_row = first_seen.first->second;
			present_of_row[i] = present_of_row[prev_row];
			for (idx_t c = 0; c < COMPONENT_COUNT; c++) {
				if (present_of_row[i][c]) {
					child_data[c][i] = child_data[c][prev_row];
					FlatVector::SetNull(anofox::VectorRef(children[c]), i, false);
				}
			}
			continue;
		}

		// Write the libpostal component values straight into the child vectors
		// (no intermediate std::string or Value copies).
		auto input_str = inputs[idx].GetString();
		// libpostal can return the same label more than once (e.g. 'road' for
		// both 'prinsengracht' and 'gv' in '1016 GV Amsterdam'); the values of a
		// repeated label are joined with a space in the order libpostal returns
		// them instead of the last one overwriting the earlier ones.
		manager.ParseAddress(input_str, [&](char **labels, char **values, size_t count) {
			std::string joined[COMPONENT_COUNT];
			auto &present = present_of_row[i];
			for (size_t component = 0; component < count; component++) {
				for (idx_t c = 0; c < COMPONENT_COUNT; c++) {
					if (std::strcmp(labels[component], COMPONENT_LABELS[c]) == 0) {
						if (present[c]) {
							joined[c] += ' ';
						}
						joined[c] += values[component];
						present[c] = true;
						break;
					}
				}
			}
			for (idx_t c = 0; c < COMPONENT_COUNT; c++) {
				if (present[c]) {
					child_data[c][i] = StringVector::AddString(anofox::VectorRef(children[c]), joined[c]);
					FlatVector::SetNull(anofox::VectorRef(children[c]), i, false);
				}
			}
		});
	}

	if (args.AllConstant()) {
		result.SetVectorType(VectorType::CONSTANT_VECTOR);
	}
}

void PostalExpandAddressFunction(DataChunk &args, ExpressionState &state, Vector &result) {
	auto &context = state.GetContext();
	auto &manager = PostalManager::Instance();

	auto &input = args.data[0];
	UnifiedVectorFormat input_data;
	input.ToUnifiedFormat(args.size(), input_data);
	auto inputs = UnifiedVectorFormat::GetData<string_t>(input_data);

	result.SetVectorType(VectorType::FLAT_VECTOR);
	auto list_entries = duckdb_compat::FlatData<list_entry_t>(result);
	auto &expansion_child = ListVector::GetEntry(result);

	// Initialize libpostal lazily on the first non-NULL row so NULL-only
	// queries never require the data bundle.
	bool initialization_checked = false;

	// Each distinct address of the chunk is expanded once; the keys point into the
	// input vector and map to the first row with that address.
	std::unordered_map<std::string_view, idx_t> seen;

	for (idx_t i = 0; i < args.size(); i++) {
		auto idx = input_data.sel->get_index(i);

		if (!input_data.validity.RowIsValid(idx)) {
			FlatVector::SetNull(result, i, true);
			continue;
		}

		if (!initialization_checked) {
			manager.EnsureInitialized(context);
			initialization_checked = true;
		}

		const auto first_seen =
		    seen.emplace(std::string_view(inputs[idx].GetData(), inputs[idx].GetSize()), i);
		if (!first_seen.second) {
			// Every row gets a slice of its own; the strings themselves live in the
			// heap of the child vector and are shared
			const auto prev_entry = list_entries[first_seen.first->second];
			const auto offset = ListVector::GetListSize(result);
			ListVector::Reserve(result, offset + prev_entry.length);
			// Fetched after Reserve: growing the child may reallocate its data
			auto child_data = duckdb_compat::FlatData<string_t>(expansion_child);
			for (idx_t k = 0; k < prev_entry.length; k++) {
				child_data[offset + k] = child_data[prev_entry.offset + k];
			}
			ListVector::SetListSize(result, offset + prev_entry.length);
			list_entries[i].offset = offset;
			list_entries[i].length = prev_entry.length;
			continue;
		}

		// Write the libpostal expansions straight into the list child vector
		// (reserve once per row, no per-element Value construction).
		auto input_str = inputs[idx].GetString();
		manager.ExpandAddress(input_str, [&](char **expansions, size_t count) {
			auto offset = ListVector::GetListSize(result);
			ListVector::Reserve(result, offset + count);
			// Re-fetch after Reserve: growing the child may reallocate its data.
			auto child_data = duckdb_compat::FlatData<string_t>(expansion_child);
			for (size_t k = 0; k < count; k++) {
				child_data[offset + k] = StringVector::AddString(expansion_child, expansions[k]);
			}
			ListVector::SetListSize(result, offset + count);
			list_entries[i].offset = offset;
			list_entries[i].length = count;
		});
	}

	if (args.AllConstant()) {
		result.SetVectorType(VectorType::CONSTANT_VECTOR);
	}
}

ScalarFunction CreateParseFunction(const string &name) {
	ScalarFunction function(duckdb_compat::FunctionName(name), {LogicalTypeId::VARCHAR},
	                        LogicalType::STRUCT({{"house_number", LogicalTypeId::VARCHAR},
	                                             {"road", LogicalTypeId::VARCHAR},
	                                             {"city", LogicalTypeId::VARCHAR},
	                                             {"state", LogicalTypeId::VARCHAR},
	                                             {"postcode", LogicalTypeId::VARCHAR},
	                                             {"country", LogicalTypeId::VARCHAR}}),
	                        PostalParseAddressFunction);
	duckdb_compat::SetNullHandling(function, FunctionNullHandling::SPECIAL_HANDLING);
	// Not CONSISTENT: the first call needs a client context to find or download the data
	duckdb_compat::SetStability(function, FunctionStability::CONSISTENT_WITHIN_QUERY);
	return function;
}

ScalarFunction CreateExpandFunction(const string &name) {
	ScalarFunction function(duckdb_compat::FunctionName(name), {LogicalTypeId::VARCHAR}, LogicalType::LIST(LogicalTypeId::VARCHAR),
	                        PostalExpandAddressFunction);
	duckdb_compat::SetNullHandling(function, FunctionNullHandling::SPECIAL_HANDLING);
	duckdb_compat::SetStability(function, FunctionStability::CONSISTENT_WITHIN_QUERY);
	return function;
}

struct PostalStatusState : public GlobalTableFunctionState {
	bool done = false;
};

unique_ptr<GlobalTableFunctionState> PostalStatusInit(ClientContext &, TableFunctionInitInput &) {
	return make_uniq<PostalStatusState>();
}

unique_ptr<FunctionData> PostalStatusBind(ClientContext &, TableFunctionBindInput &, vector<LogicalType> &return_types,
                                          duckdb_compat::BindNames &names) {
	PostHogTelemetry::Instance().RecordFunctionCall("postal_status");
	names.emplace_back("initialized");
	return_types.emplace_back(LogicalTypeId::BOOLEAN);
	names.emplace_back("data_present");
	return_types.emplace_back(LogicalTypeId::BOOLEAN);
	names.emplace_back("data_dir");
	return_types.emplace_back(LogicalTypeId::VARCHAR);
	return nullptr;
}

// Telemetry bind functions for scalar functions
unique_ptr<FunctionData> PostalParseAddressBind(ClientContext &) {
	PostHogTelemetry::Instance().RecordFunctionCall("postal_parse_address");
	return nullptr;
}

unique_ptr<FunctionData> PostalExpandAddressBind(ClientContext &) {
	PostHogTelemetry::Instance().RecordFunctionCall("postal_expand_address");
	return nullptr;
}

unique_ptr<FunctionData> PostalLoadDataBind(ClientContext &) {
	PostHogTelemetry::Instance().RecordFunctionCall("postal_load_data");
	return nullptr;
}

void PostalStatusFunction(ClientContext &context, TableFunctionInput &input, DataChunk &output) {
	auto &state = input.global_state->Cast<PostalStatusState>();
	if (state.done) {
		return;
	}

	auto status = PostalManager::Instance().GetStatus(context);
	duckdb_compat::SetChildCardinality(output, 1);
	output.SetValue(0, 0, Value::BOOLEAN(status.initialized));
	output.SetValue(1, 0, Value::BOOLEAN(status.data_present));
	output.SetValue(2, 0, Value(status.data_dir));
	state.done = true;
}

TableFunction CreateStatusFunction(const string &name) {
	return TableFunction(duckdb_compat::FunctionName(name), {}, DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, PostalStatusFunction), DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, PostalStatusBind), PostalStatusInit);
}

void PostalLoadDataFunction(DataChunk &, ExpressionState &state, Vector &result) {
	auto &context = state.GetContext();
	PostalManager::Instance().LoadData(context);
	result.SetVectorType(VectorType::CONSTANT_VECTOR);
	auto out = ConstantVector::GetData<bool>(result);
	out[0] = true;
	ConstantVector::SetNull(result, false);
}

ScalarFunction CreateLoadFunction() {
	ScalarFunction function("anofox_tab_postal_load_data", {}, LogicalTypeId::BOOLEAN, PostalLoadDataFunction);
	duckdb_compat::SetNullHandling(function, FunctionNullHandling::SPECIAL_HANDLING);
	duckdb_compat::SetStability(function, FunctionStability::VOLATILE);
	return function;
}

} // namespace

void RegisterPostalOptions(ExtensionLoader &loader) {
	auto &config = DBConfig::GetConfig(loader.GetDatabaseInstance());
	config.AddExtensionOption("anofox_tab_postal_data_path",
	                          "Directory storing libpostal assets",
	                          LogicalTypeId::VARCHAR, Value(postal::DEFAULT_POSTAL_DIR), SetPostalDataPathOption);
	config.AddExtensionOption("anofox_tab_postal_auto_download",
	                          "Download the libpostal data (about 500 MB) on the first postal_parse_address / "
	                          "postal_expand_address call when it is not in anofox_tab_postal_data_path; false raises "
	                          "an error instead (postal_load_data() still downloads it)",
	                          LogicalTypeId::BOOLEAN, Value::BOOLEAN(true), SetPostalAutoDownloadOption);
}

void RegisterPostalFunctions(ExtensionLoader &loader) {
	// Note: RegisterPostalOptions is called separately by the extension entry
	// point (LoadInternal); do not register options twice here.

	// Register postal_parse_address
	{
		FunctionDescription desc;
		desc.description = "Parses a free-form postal address string into its structural components (house_number, road, city, state, postcode, country).";
		desc.parameter_names = {"address"};
		desc.parameter_types = {LogicalType::VARCHAR};
		desc.examples = {"SELECT postal_parse_address('123 Main St, Springfield, IL 62701');"};
		desc.categories = {"postal", "address"};
		ScalarFunction parse_func = CreateParseFunction("anofox_tab_postal_parse_address");
		parse_func.SetBindCallback(&ScalarContextBind<PostalParseAddressBind>::Bind);
		RegisterScalarFunctionWithAlias(loader, parse_func, "postal_parse_address", {std::move(desc)});
	}

	// Register postal_expand_address
	{
		FunctionDescription desc;
		desc.description = "Expands a postal address into all normalized variants using libpostal.";
		desc.parameter_names = {"address"};
		desc.parameter_types = {LogicalType::VARCHAR};
		desc.examples = {"SELECT postal_expand_address('123 main st springfield il');"};
		desc.categories = {"postal", "address"};
		ScalarFunction expand_func = CreateExpandFunction("anofox_tab_postal_expand_address");
		expand_func.SetBindCallback(&ScalarContextBind<PostalExpandAddressBind>::Bind);
		RegisterScalarFunctionWithAlias(loader, expand_func, "postal_expand_address", {std::move(desc)});
	}

	// Register postal_status (telemetry in DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, PostalStatusBind))
	{
		FunctionDescription desc;
		desc.description = "Returns the current status of the libpostal address parser, including whether it is initialized and the data directory path.";
		desc.examples = {"SELECT * FROM postal_status();"};
		desc.categories = {"postal", "status"};
		TableFunction status_func = CreateStatusFunction("anofox_tab_postal_status");
		RegisterTableFunctionWithAlias(loader, status_func, "postal_status", {std::move(desc)});
	}

	// Register postal_load_data
	{
		FunctionDescription desc;
		desc.description = "Downloads and installs the libpostal data bundle (~500 MB) required for address parsing and expansion.";
		desc.examples = {"SELECT postal_load_data();"};
		desc.categories = {"postal", "setup"};
		ScalarFunction load_func = CreateLoadFunction();
		load_func.name = "anofox_tab_postal_load_data";
		load_func.SetBindCallback(&ScalarContextBind<PostalLoadDataBind>::Bind);
		RegisterScalarFunctionWithAlias(loader, load_func, "postal_load_data", {std::move(desc)});
	}
}

} // namespace anofox
} // namespace duckdb

#endif // HAVE_LIBPOSTAL
