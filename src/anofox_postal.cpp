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

#include <cerrno>
#include <chrono>
#include <cstring>
#include <curl/curl.h>
#include <fstream>
#include <libpostal/libpostal.h>
#include <memory>
#include <mutex>
#include <spawn.h>
#include <string>
#include <sys/wait.h>
#include <thread>

extern char **environ;

namespace duckdb {
namespace anofox {
namespace postal {

namespace {
constexpr const char *POSTAL_BASE_URL = "https://public-read-libpostal-data.s3.amazonaws.com/v1.1.0/";
const std::vector<std::string> POSTAL_ASSETS = {"language_classifier.tar.gz", "libpostal_data.tar.gz",
                                                "parser.tar.gz"};

// Callback for libcurl to write data to file
static size_t WriteDataToFile(void *ptr, size_t size, size_t nmemb, FILE *stream) {
	return fwrite(ptr, size, nmemb, stream);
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
//! No shell is involved, so the paths are never re-interpreted.
static void ExtractTarball(const std::string &archive_path, const std::string &target_dir) {
	ValidateExtractionPath(archive_path);
	ValidateExtractionPath(target_dir);

	std::vector<std::string> arguments = {"tar", "-xzf", archive_path, "-C", target_dir};
	std::vector<char *> argv;
	argv.reserve(arguments.size() + 1);
	for (auto &argument : arguments) {
		argv.push_back(const_cast<char *>(argument.c_str()));
	}
	argv.push_back(nullptr);

	pid_t pid = -1;
	const int spawn_result = posix_spawnp(&pid, "tar", nullptr, nullptr, argv.data(), environ);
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
//! parser model are present (what postal_status() reports as data_present).
static bool IsPostalDataComplete(FileSystem &fs, const std::string &dir) {
	if (!fs.DirectoryExists(dir)) {
		return false;
	}
	std::ifstream classifier_stream(fs.JoinPath(dir, POSTAL_CLASSIFIER_FILE));
	std::ifstream parser_stream(fs.JoinPath(dir, POSTAL_PARSER_FILE));
	return classifier_stream.good() && parser_stream.good();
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
	initialized = false;
}

void PostalManager::EnsureInitialized(ClientContext &context) {
	if (!initialized.load()) {
		AnofoxTrace(AnofoxLogLevel::Debug, "Postal EnsureInitialized triggered");
		std::lock_guard<std::mutex> lock(init_lock);
		if (!initialized.load()) {
			Initialize(context);
		}
	}
	if (!initialized.load()) {
		AnofoxTrace(AnofoxLogLevel::Error, "Postal initialization failed");
		throw IOException("Failed to initialize libpostal. Use anofox_tab_postal_load_data() to download assets.");
	}
	AnofoxTrace(AnofoxLogLevel::Debug, "Postal already initialized");
}

bool PostalManager::TryParseAvailable(ClientContext &context, const std::string &input,
                                      std::map<std::string, std::vector<std::string>> &parts) {
    {
        std::lock_guard<std::mutex> lock(init_lock);
        if (!initialized.load()) {
            if (!GetStatusInternal(context).data_present) {
                AnofoxTrace(AnofoxLogLevel::Debug, "postal: matching abstains; local data unavailable");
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
	std::lock_guard<std::mutex> lock(postal_lock);
	libpostal_address_parser_options_t options = libpostal_get_address_parser_default_options();
	// RAII (issue #60): the response is destroyed even if building the result
	// strings throws.
	struct ParserResponseDestroy {
		void operator()(libpostal_address_parser_response_t *response) const {
			libpostal_address_parser_response_destroy(response);
		}
	};
	UniqueHandle<libpostal_address_parser_response_t *, ParserResponseDestroy, nullptr> parsed(
	    libpostal_parse_address(const_cast<char *>(input.c_str()), options));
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
	std::lock_guard<std::mutex> lock(postal_lock);
	libpostal_normalize_options_t options = libpostal_get_default_options();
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
	guard.expansions = libpostal_expand_address(const_cast<char *>(input.c_str()), options, &guard.count);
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
	auto &fs = FileSystem::GetFileSystem(context);
	auto data_dir = ResolveDataDirectory(context);
	if (!fs.DirectoryExists(data_dir)) {
		fs.CreateDirectoriesRecursive(data_dir);
	}

	// Initialize libcurl global state once per process (RAII, process lifetime)
	EnsureCurlGlobalInit();

	for (const auto &asset : POSTAL_ASSETS) {
		auto url = std::string(POSTAL_BASE_URL) + asset;
		auto destination = fs.JoinPath(data_dir, asset);

		// Robust libcurl-based download with retry logic
		const int max_retries = 5;
		bool download_success = false;
		std::string last_error;

		for (int attempt = 1; attempt <= max_retries && !download_success; attempt++) {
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

			// Configure curl options
			curl_easy_setopt(curl.get(), CURLOPT_URL, url.c_str());
			curl_easy_setopt(curl.get(), CURLOPT_WRITEFUNCTION, WriteDataToFile);
			curl_easy_setopt(curl.get(), CURLOPT_WRITEDATA, file.get());
			curl_easy_setopt(curl.get(), CURLOPT_FOLLOWLOCATION, 1L);  // Follow redirects
			curl_easy_setopt(curl.get(), CURLOPT_CONNECTTIMEOUT, 10L);  // 10s connection timeout
			curl_easy_setopt(curl.get(), CURLOPT_TIMEOUT, 300L);  // 5 minute total timeout
			curl_easy_setopt(curl.get(), CURLOPT_FAILONERROR, 1L);  // Fail on HTTP error codes
			curl_easy_setopt(curl.get(), CURLOPT_SSL_VERIFYPEER, 1L);  // Verify SSL certificates
			curl_easy_setopt(curl.get(), CURLOPT_SSL_VERIFYHOST, 2L);  // Verify hostname matches cert
			ConfigureCurlCaBundle(curl.get(), "postal");  // A CA bundle that exists on this system

			// Perform the download
			CURLcode res = curl_easy_perform(curl.get());
			long http_code = 0;
			curl_easy_getinfo(curl.get(), CURLINFO_RESPONSE_CODE, &http_code);

			// Release handles before inspecting the result so the file is flushed
			curl.reset();
			file.reset();

			if (res == CURLE_OK) {
				download_success = true;
				AnofoxTrace(AnofoxLogLevel::Info, "Postal download complete for " + asset);
			} else {
				last_error = std::string(curl_easy_strerror(res)) + " (HTTP " + std::to_string(http_code) + ")" +
				             CurlCaErrorHint(res);
				AnofoxTrace(AnofoxLogLevel::Warn,
					"Postal download attempt " + std::to_string(attempt) + " failed: " + last_error);

				// Remove partially downloaded file
				fs.RemoveFile(destination);

				if (attempt < max_retries) {
					// Exponential backoff: wait 2s, 4s, 8s, 16s between retry attempts
					int wait_time = 1 << attempt;  // 2^attempt
					AnofoxTrace(AnofoxLogLevel::Info, "Waiting " + std::to_string(wait_time) + "s before retry");
					std::this_thread::sleep_for(std::chrono::seconds(wait_time));
				}
			}
		}

		if (!download_success) {
			AnofoxTrace(AnofoxLogLevel::Error, "Postal download failed after " + std::to_string(max_retries) + " attempts");
			throw IOException("Failed to download '" + asset + "' from " + url + " after " + std::to_string(max_retries) +
			                  " attempts: " + last_error);
		}

		// Extract the tarball without involving a shell
		AnofoxTrace(AnofoxLogLevel::Debug, "Postal extracting " + asset);
		try {
			ExtractTarball(destination, data_dir);
		} catch (const std::exception &) {
			AnofoxTrace(AnofoxLogLevel::Error, "Postal extract failed for " + destination);
			throw;
		}
		fs.RemoveFile(destination);
	}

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
	initialized = true;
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

		// Write the libpostal component values straight into the child vectors
		// (no intermediate std::string or Value copies).
		auto input_str = inputs[idx].GetString();
		// libpostal can return the same label more than once (e.g. 'road' for
		// both 'prinsengracht' and 'gv' in '1016 GV Amsterdam'); the values of a
		// repeated label are joined with a space in the order libpostal returns
		// them instead of the last one overwriting the earlier ones.
		manager.ParseAddress(input_str, [&](char **labels, char **values, size_t count) {
			std::string joined[COMPONENT_COUNT];
			bool present[COMPONENT_COUNT] = {};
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
	duckdb_compat::SetStability(function, FunctionStability::CONSISTENT);
	return function;
}

ScalarFunction CreateExpandFunction(const string &name) {
	ScalarFunction function(duckdb_compat::FunctionName(name), {LogicalTypeId::VARCHAR}, LogicalType::LIST(LogicalTypeId::VARCHAR),
	                        PostalExpandAddressFunction);
	duckdb_compat::SetNullHandling(function, FunctionNullHandling::SPECIAL_HANDLING);
	duckdb_compat::SetStability(function, FunctionStability::CONSISTENT);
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
