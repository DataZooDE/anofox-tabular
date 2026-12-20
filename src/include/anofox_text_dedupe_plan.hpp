#pragma once
#include "anofox_text_record_plan.hpp"
namespace duckdb {
namespace anofox {
namespace dedupe {
struct SQLPlan {
    text_match::RecordTypePlan fields;
    LogicalType id_type;
    string source_cte, ordered_source, id_column;
    vector<string> block_columns;
    string retrieval = "auto";
    double threshold = 0.93;
    int64_t block_k = 20, max_strict_group = 1000;
    bool pairs = false, truncate = true;
};
// Schema/settings only: source rows and type inference remain in the returned
// execution plan. The caller must attach its internal operators to this CTE.
SQLPlan BindSQLPlan(ClientContext &context, TableFunctionBindInput &input);
} // namespace dedupe
} // namespace anofox
} // namespace duckdb
