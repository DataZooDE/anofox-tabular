#pragma once
#include "duckdb.hpp"
#include "duckdb/function/table_function.hpp"

namespace duckdb {
namespace anofox {
namespace text_match {
// SQL fragments share the records caller's native/header/override validation
// and execution-time DISTINCT sampling. The owner supplies one materialized
// __anofox_source relation with projection and a __valid column.
struct RecordTypePlan {
    string projection, ctes, type_rows;
    vector<string> columns;
    vector<bool> categorical, lost_zeros;
    string region;
};
RecordTypePlan BuildDedupeTypePlan(ClientContext &context, TableFunctionBindInput &input);
} // namespace text_match
} // namespace anofox
} // namespace duckdb
