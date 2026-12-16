#pragma once
#include "duckdb/main/extension/extension_loader.hpp"
namespace duckdb {
namespace anofox {
void RegisterTextCatalogueFunctions(ExtensionLoader &loader);
} // namespace anofox
} // namespace duckdb
