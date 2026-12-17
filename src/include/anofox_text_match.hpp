#pragma once
#include "duckdb.hpp"
#include "duckdb_compat.hpp"
namespace duckdb {
namespace anofox {
namespace text_match {
void RegisterRecordFunctions(ExtensionLoader &loader);
void RegisterMatchFunctions(ExtensionLoader &loader);
}
} // namespace anofox
} // namespace duckdb
