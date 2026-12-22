#pragma once

#if HAVE_LIBPOSTAL

#include "duckdb/main/extension/extension_loader.hpp"
#include "duckdb/main/client_context.hpp"

#include <atomic>
#include <functional>
#include <mutex>
#include <map>
#include <string>
#include <vector>

namespace duckdb {
namespace anofox {

void RegisterPostalOptions(ExtensionLoader &loader);
void RegisterPostalFunctions(ExtensionLoader &loader);

namespace postal {

struct PostalStatus {
	bool initialized = false;
	bool data_present = false;
	std::string data_dir;
};

class PostalManager {
public:
	static PostalManager &Instance();

	void EnsureInitialized(ClientContext &context);
    //! Matching/profiling must not implicitly download postal data. Retain all
    //! labels, including units/sub-buildings omitted by the public six-field API.
    bool TryParseAvailable(ClientContext &context, const std::string &input,
                           std::map<std::string, std::vector<std::string>> &parts);
	void LoadData(ClientContext &context);
	//! Parses `input` and invokes `visit(labels, values, count)` on the raw
	//! libpostal component arrays. The callback writes the values straight into
	//! DuckDB vectors, so no intermediate std::string copies are made; the
	//! libpostal response is released on every exit path.
	void ParseAddress(const std::string &input,
	                  const std::function<void(char **labels, char **values, size_t count)> &visit);
	//! Expands `input` and invokes `visit(expansions, count)` on the raw
	//! libpostal expansion array (same direct-write contract as ParseAddress).
	void ExpandAddress(const std::string &input,
	                   const std::function<void(char **expansions, size_t count)> &visit);
	PostalStatus GetStatus(ClientContext &context);

	void SetDataDirectory(const std::string &path);
	std::string GetDataDirectory() const;
	//! anofox_tab_postal_auto_download: whether the first parse/expand call may
	//! download the data bundle when it is missing (postal_load_data() always may).
	void SetAutoDownload(bool enabled);

private:
	PostalManager();
	~PostalManager();

	//! Performs libpostal setup. Caller must hold init_lock.
	void Initialize(ClientContext &context, bool allow_download = true);
	//! Downloads and extracts the data bundle into a staging directory next to the
	//! data directory, then renames it into place, so an interrupted download never
	//! leaves partial data behind. Refused under enable_external_access = false.
	//! Caller must hold init_lock.
	void LoadDataInternal(ClientContext &context);
	//! Expands the configured directory; at the default, falls back to a
	//! complete cwd-relative copy of older versions. Caller must hold init_lock.
	std::string ResolveDataDirectory(ClientContext &context) const;
	//! Computes the current status. Caller must hold init_lock.
	PostalStatus GetStatusInternal(ClientContext &context) const;
	//! Tears down exactly the libpostal stages that completed setup. Caller holds postal_lock.
	void TeardownInitializedStages();

	std::atomic<bool> initialized {false};
	//! Guards data_directory and all libpostal setup/download state.
	//! Mutable so const accessors can lock it.
	mutable std::mutex init_lock;
	//! Serializes the libpostal calls that use its shared state: setup, teardown,
	//! parse and expand. A result belongs to the calling thread, so reading it (the
	//! `visit` callbacks) and destroying it happen without the lock.
	//! Lock order: init_lock then postal_lock.
	std::mutex postal_lock;
	std::string data_directory;
	std::atomic<bool> auto_download {true};
	//! The legacy-directory and missing-home notices are logged once per process.
	mutable std::atomic<bool> legacy_notice_logged {false};
	mutable std::atomic<bool> no_home_notice_logged {false};
	//! Per-stage setup tracking so a failed initialization only rolls back
	//! the stages that actually completed.
	bool core_ready = false;
	bool parser_ready = false;
	bool classifier_ready = false;
};

} // namespace postal

} // namespace anofox
} // namespace duckdb

#endif // HAVE_LIBPOSTAL
