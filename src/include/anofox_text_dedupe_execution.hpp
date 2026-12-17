#pragma once
#include "anofox_text_dedupe_prepare.hpp"
#include "duckdb_compat.hpp"
namespace duckdb {
namespace anofox {
namespace dedupe {
std::shared_ptr<Preparation> GetPreparedExecution(ClientContext &context,uint64_t handle);
void RegisterDedupeFunctions(ExtensionLoader &loader);
void RegisterDedupeInternalFunctions(ExtensionLoader &loader);
} // namespace dedupe
} // namespace anofox
} // namespace duckdb
