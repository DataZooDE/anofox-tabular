#pragma once
namespace duckdb {
class ExtensionLoader;
namespace anofox {
void RegisterTextMatchOptions(ExtensionLoader &loader);
void RegisterTextMatchFunctions(ExtensionLoader &loader);
} // namespace anofox
} // namespace duckdb
