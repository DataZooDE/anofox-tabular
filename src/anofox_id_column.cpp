#include "anofox_id_column.hpp"

#include "anofox_sql_utils.hpp"
#include "anofox_trace.hpp"
#include "duckdb/common/exception.hpp"
#include "duckdb/common/string_util.hpp"
#include "duckdb/common/vector_operations/vector_operations.hpp"

#include <algorithm>
#include <utility>

namespace duckdb {
namespace anofox {

namespace {

//! The requested id column name, or "" when the parameter is absent or NULL
std::string RequestedIdColumn(TableFunctionBindInput &input, const std::string &function_name, bool row_level,
                              const std::string &row_level_mode) {
	auto param = duckdb_compat::FindNamedParameter(input.named_parameters, ID_COLUMN_PARAMETER);
	if (!param || param->IsNull()) {
		return std::string();
	}
	auto requested = param->ToString();
	if (requested.empty()) {
		throw BinderException("%s: id_column must be a non-empty column name", function_name);
	}
	if (!row_level) {
		throw BinderException("%s: id_column requires output_mode '%s' (or 'rows')", function_name, row_level_mode);
	}
	return requested;
}

} // namespace

std::string IdColumn::SelectSuffix() const {
	return Enabled() ? ", " + QuoteSqlIdentifier(name) : std::string();
}

void AddIdColumnParameter(TableFunction &function) {
	duckdb_compat::AddNamedParameter(function, ID_COLUMN_PARAMETER, LogicalType(LogicalTypeId::VARCHAR));
}

IdColumn BindIdColumn(ClientContext &context, TableFunctionBindInput &input, const std::string &function_name,
                      const std::string &table_name, bool row_level, const std::string &row_level_mode) {
	IdColumn id_column;
	const auto requested = RequestedIdColumn(input, function_name, row_level, row_level_mode);
	if (requested.empty()) {
		return id_column;
	}

	// The match is case-insensitive like DuckDB's own column resolution, the reported name is
	// the table's
	for (auto &column : RequireRelationColumns(context, function_name, table_name, {}, /*all_when_empty=*/true)) {
		if (StringUtil::CIEquals(column.name, requested)) {
			id_column.name = column.name;
			id_column.type = column.type;
			break;
		}
	}
	if (!id_column.Enabled()) {
		throw BinderException("%s: id_column '%s' not found in table '%s'", function_name, requested, table_name);
	}

	AnofoxTrace(AnofoxLogLevel::Debug, function_name + ": id_column '" + id_column.name + "' (" +
	                                       id_column.type.ToString() + ") passed through from '" + table_name + "'");
	return id_column;
}

IdColumn BindIdColumnFromSchema(TableFunctionBindInput &input, const std::string &function_name,
                                const vector<std::string> &input_names, const vector<LogicalType> &input_types,
                                bool row_level, const std::string &row_level_mode, idx_t &out_col_idx) {
	IdColumn id_column;
	out_col_idx = DConstants::INVALID_INDEX;
	const auto requested = RequestedIdColumn(input, function_name, row_level, row_level_mode);
	if (requested.empty()) {
		return id_column;
	}
	for (idx_t i = 0; i < input_names.size(); i++) {
		if (StringUtil::CIEquals(input_names[i], requested)) {
			id_column.name = input_names[i];
			id_column.type = input_types[i];
			out_col_idx = i;
			return id_column;
		}
	}
	throw BinderException("%s: id_column '%s' not found in the input query", function_name, requested);
}

void InsertIdColumn(const IdColumn &id_column, const std::string &function_name, vector<LogicalType> &return_types,
                    duckdb_compat::BindNames &names) {
	if (!id_column.Enabled()) {
		return;
	}
	D_ASSERT(!names.empty() && duckdb_compat::Str(names[0]) == "row_id");
	for (auto &name : names) {
		if (StringUtil::CIEquals(duckdb_compat::Str(name), id_column.name)) {
			throw BinderException("%s: id_column '%s' collides with output column '%s'; rename or alias it first",
			                      function_name, id_column.name, duckdb_compat::Str(name));
		}
	}
	names.emplace(names.begin() + 1, id_column.name);
	return_types.insert(return_types.begin() + 1, id_column.type);
}

std::string NormalizeAnomalyOutputMode(const std::string &raw_mode, const std::string &canonical_row_mode,
                                       const std::string &function_name) {
	const std::string mode = LowerOption(raw_mode);
	if (mode == "summary") {
		return mode;
	}
	if (mode == canonical_row_mode || mode == "rows") {
		return canonical_row_mode;
	}
	throw BinderException("%s: output_mode must be 'summary' or '%s' (or 'rows')", function_name, canonical_row_mode);
}

//===--------------------------------------------------------------------===//
// IdColumnBuffer
//===--------------------------------------------------------------------===//

IdColumnBuffer::IdColumnBuffer(ClientContext &context, const LogicalType &type)
    : rows_(context, vector<LogicalType> {type}) {
	append_chunk_.InitializeEmpty(vector<LogicalType> {type});
}

void IdColumnBuffer::Append(Vector &id, const SelectionVector &rows, idx_t count) {
	if (count == 0) {
		return;
	}
	append_chunk_.data[0].Slice(id, rows, count);
	duckdb_compat::SetChildCardinality(append_chunk_, count);
	rows_.Append(append_chunk_);
}

idx_t IdColumnBuffer::NextChunk() {
	if (!scan_started_) {
		scan_started_ = true;
		rows_.InitializeScan(scan_state_);
		rows_.InitializeScanChunk(scan_chunk_);
	}
	if (!rows_.Scan(scan_state_, scan_chunk_)) {
		return 0;
	}
	return scan_chunk_.size();
}

void IdColumnBuffer::CopyChunk(Vector &result) const {
	VectorOperations::Copy(scan_chunk_.data[0], result, scan_chunk_.size(), 0, 0);
}

std::vector<Value> IdColumnBuffer::Fetch(const std::vector<size_t> &positions) const {
	std::vector<Value> result(positions.size(), Value(rows_.Types()[0]));
	if (positions.empty()) {
		return result;
	}
	// (position, slot in the result), in scan order; a position may be requested several times
	std::vector<std::pair<size_t, size_t>> requests;
	requests.reserve(positions.size());
	for (size_t slot = 0; slot < positions.size(); slot++) {
		requests.emplace_back(positions[slot], slot);
	}
	std::sort(requests.begin(), requests.end());

	ColumnDataScanState state;
	DataChunk chunk;
	rows_.InitializeScan(state);
	rows_.InitializeScanChunk(chunk);
	size_t next = 0;
	size_t chunk_begin = 0;
	while (next < requests.size() && rows_.Scan(state, chunk)) {
		const size_t chunk_end = chunk_begin + chunk.size();
		for (; next < requests.size() && requests[next].first < chunk_end; next++) {
			result[requests[next].second] = chunk.GetValue(0, requests[next].first - chunk_begin);
		}
		chunk_begin = chunk_end;
	}
	if (next < requests.size()) {
		throw InternalException("id_column: row %llu is not buffered", static_cast<uint64_t>(requests[next].first));
	}
	return result;
}

} // namespace anofox
} // namespace duckdb
