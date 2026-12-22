#pragma once

#include "duckdb.hpp"
#include "duckdb/common/types/column/column_data_collection.hpp"
#include "duckdb/common/types/data_chunk.hpp"
#include "duckdb/common/types/selection_vector.hpp"
#include "duckdb/common/types/vector.hpp"
#include "duckdb/function/table_function.hpp"
#include "duckdb_compat.hpp"

#include <string>
#include <vector>

namespace duckdb {
namespace anofox {

//===--------------------------------------------------------------------===//
// id_column: pass an identifier column through row-level outputs (#108)
//===--------------------------------------------------------------------===//
//
// Row-level table functions (isolation_forest / isolation_forest_mv 'scores',
// dbscan / dbscan_mv 'clusters', outlier_tree 'outliers', pii_audit_table)
// identify rows by a positional row_id. With the optional named parameter
// `id_column := '<col>'` the value of that column is added to every output
// row, directly after row_id, with the column's own name and type.
//
// Alignment contract: the id must be read together with the analyzed values
// (from the same input chunk, or by appending IdColumn::SelectSuffix() to the
// select list of the same internal query) and captured for every row that is
// analyzed, so rows skipped for NULL features cannot shift the ids. NULL ids are
// passed through; they never filter rows.

//! Named parameter name, as written in SQL.
constexpr const char *ID_COLUMN_PARAMETER = "id_column";

struct IdColumn {
	//! Column name as resolved against the source table ("" = not requested)
	std::string name;
	//! The column's type in the source table
	LogicalType type;

	bool Enabled() const {
		return !name.empty();
	}

	//! ", \"<name>\"" to append to an internal select list, "" when disabled
	std::string SelectSuffix() const;
};

//! Declare the optional `id_column` named parameter on a table function.
void AddIdColumnParameter(TableFunction &function);

//! Resolve the `id_column` named parameter at bind time against the relation
//! `table_name`, bound in the caller's context (TEMP tables, views and files included).
//! row_level tells whether the selected output mode emits one row per input
//! row; row_level_mode names that mode for the error message. Throws a
//! BinderException for a non-row-level mode or a column the table lacks.
IdColumn BindIdColumn(ClientContext &context, TableFunctionBindInput &input, const std::string &function_name,
                      const std::string &table_name, bool row_level, const std::string &row_level_mode);

//! Resolve the `id_column` named parameter of a function with a TABLE argument
//! against the columns of its input. out_col_idx is the position of the id column in
//! the input, or DConstants::INVALID_INDEX when the parameter is absent or NULL.
//! Throws the same errors as BindIdColumn.
IdColumn BindIdColumnFromSchema(TableFunctionBindInput &input, const std::string &function_name,
                                const vector<std::string> &input_names, const vector<LogicalType> &input_types,
                                bool row_level, const std::string &row_level_mode, idx_t &out_col_idx);

//! Insert the id column into the bound schema directly after row_id (which
//! must be the first output column). Throws a BinderException when the id
//! column's name collides with an output column. No-op when disabled.
void InsertIdColumn(const IdColumn &id_column, const std::string &function_name, vector<LogicalType> &return_types,
                    duckdb_compat::BindNames &names);

//! The output mode of an anomaly function: 'summary' or its row-level mode
//! (canonical_row_mode: 'scores', 'clusters' or 'outliers'), case-insensitive. 'rows'
//! names the row-level mode of every function and is returned as canonical_row_mode.
//! Throws a BinderException for any other mode.
std::string NormalizeAnomalyOutputMode(const std::string &raw_mode, const std::string &canonical_row_mode,
                                       const std::string &function_name);

//! The id_column values of the analyzed rows, stored columnar in the order they were
//! appended. Read either sequentially (NextChunk) or for a few rows (Fetch).
class IdColumnBuffer {
public:
	IdColumnBuffer(ClientContext &context, const LogicalType &type);

	//! Append the ids of the `count` rows `rows` of input column `id`
	void Append(Vector &id, const SelectionVector &rows, idx_t count);
	//! Advance the sequential read; returns the number of ids in the next chunk (at most
	//! STANDARD_VECTOR_SIZE), 0 at the end
	idx_t NextChunk();
	//! Copy the ids of the current chunk to the start of `result`
	void CopyChunk(Vector &result) const;
	//! The ids of the rows at the given positions (in append order), in request order.
	//! Takes one pass over the buffer and memory proportional to `positions`.
	std::vector<Value> Fetch(const std::vector<size_t> &positions) const;

private:
	ColumnDataCollection rows_;
	DataChunk append_chunk_;
	ColumnDataScanState scan_state_;
	DataChunk scan_chunk_;
	bool scan_started_ = false;
};

} // namespace anofox
} // namespace duckdb
