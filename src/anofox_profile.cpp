#include "anofox_text_type_detection.hpp"
#include "anofox_profile.hpp"
#include "anofox_check.hpp"
#include "anofox_trace.hpp"
#include "anofox_function_alias.hpp"
#include "anofox_sql_utils.hpp"
#include "telemetry.hpp"

#include "duckdb/function/table_function.hpp"
#include "duckdb/main/connection.hpp"
#include "duckdb/main/client_context.hpp"
#include "duckdb/common/exception.hpp"
#include "duckdb/common/string_util.hpp"
#include "duckdb/common/types/value.hpp"
#include "duckdb/parser/parser.hpp"
#include "duckdb/parser/tableref/subqueryref.hpp"
#include "duckdb/parser/statement/select_statement.hpp"
#include "duckdb_compat.hpp"

#include <algorithm>
#include "anofox_tabular_banner.hpp"

namespace duckdb {
namespace anofox {

namespace {

static constexpr const char *PROFILE_UUID_PATTERN = "^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$";
static constexpr const char *PROFILE_URL_PATTERN = "^https?://.+";
static constexpr const char *PROFILE_DATE_PATTERN = "^[0-9]{4}-[0-9]{2}-[0-9]{2}$";
static constexpr const char *PROFILE_NUMERIC_PATTERN = "^[0-9]+$";

//===--------------------------------------------------------------------===//
// Helpers
//===--------------------------------------------------------------------===//

// ParseSubquery is a shared helper from anofox_sql_utils.hpp.

// Escape a column/table name as a SQL string literal (single-quote escaping)
static string EscapeStringLiteral(const string &s) {
	return EscapeSqlStringLiteral(s);
}

// Escape a SQL identifier by doubling embedded double-quotes and wrapping in quotes
static string EscapeIdentifier(const string &identifier) {
	return QuoteSqlIdentifier(identifier);
}

//===--------------------------------------------------------------------===//
// Column type classification
//===--------------------------------------------------------------------===//

enum class ColumnCategory { NUMERIC, STRING, BOOLEAN, TEMPORAL, LIST, MAP_TYPE, STRUCT_TYPE, UNION_TYPE, OTHER };

static ColumnCategory ClassifyColumn(const string &data_type) {
	string upper_type = StringUtil::Upper(data_type);

	// Complex types FIRST — must precede scalar checks to avoid substring matches.
	// e.g. STRUCT(a INTEGER, b VARCHAR) would falsely match NUMERIC via "INT" if scalars came first.
	if (upper_type.rfind("STRUCT", 0) == 0) {
		return ColumnCategory::STRUCT_TYPE;
	}
	if (upper_type.rfind("MAP(", 0) == 0) {
		return ColumnCategory::MAP_TYPE;
	}
	if (upper_type.rfind("UNION(", 0) == 0) {
		return ColumnCategory::UNION_TYPE;
	}
	// T[] array notation or LIST(T)
	if (!upper_type.empty() && upper_type.back() == ']') {
		return ColumnCategory::LIST;
	}
	if (upper_type.rfind("LIST(", 0) == 0) {
		return ColumnCategory::LIST;
	}
	// An ENUM renders with its values, which would match the substring checks below:
	// ENUM('internal', 'external') contains "INT", ENUM('date_a') contains "DATE"
	if (upper_type.rfind("ENUM(", 0) == 0 || upper_type == "ENUM") {
		return ColumnCategory::OTHER;
	}

	// INTERVAL before the numeric check, which would match its "INT"
	if (upper_type == "INTERVAL") {
		return ColumnCategory::TEMPORAL;
	}

	// Scalar types
	if (upper_type.find("INT") != string::npos || upper_type == "DOUBLE" ||
	    upper_type == "FLOAT" || upper_type == "REAL" ||
	    upper_type.find("DECIMAL") != string::npos || upper_type.find("NUMERIC") != string::npos ||
	    upper_type == "HUGEINT" || upper_type == "UBIGINT" || upper_type == "UINTEGER" ||
	    upper_type == "USMALLINT" || upper_type == "UTINYINT") {
		return ColumnCategory::NUMERIC;
	}
	if (upper_type == "VARCHAR" || upper_type == "CHAR" || upper_type == "TEXT" ||
	    upper_type == "BLOB" || upper_type == "STRING" ||
	    upper_type.find("VARCHAR") != string::npos) {
		return ColumnCategory::STRING;
	}
	if (upper_type == "BOOLEAN" || upper_type == "BOOL") {
		return ColumnCategory::BOOLEAN;
	}
	if (upper_type.find("DATE") != string::npos || upper_type.find("TIMESTAMP") != string::npos ||
	    upper_type.find("TIME") != string::npos) {
		return ColumnCategory::TEMPORAL;
	}
	return ColumnCategory::OTHER;
}

// A correlation coefficient clamped to [-1, 1]. An undefined coefficient (CORR is NaN for a
// single pair or a constant column) is NULL: NaN must be tested first, since NaN > 1 is true
// in DuckDB and would clamp it to 1.0. NULL stays NULL.
static string ClampUnitSQL(const string &expr) {
	return "CASE WHEN isnan(" + expr + ") THEN NULL WHEN " + expr + " > 1 THEN 1.0 WHEN " + expr +
	       " < -1 THEN -1.0 ELSE " + expr + " END";
}

static bool IsComplexCategory(ColumnCategory cat) {
	return cat == ColumnCategory::LIST || cat == ColumnCategory::MAP_TYPE ||
	       cat == ColumnCategory::STRUCT_TYPE || cat == ColumnCategory::UNION_TYPE;
}

//===--------------------------------------------------------------------===//
// Schema introspection
//===--------------------------------------------------------------------===//

// The columns of `table_name` (name, type) in table order. A non-empty `filter` restricts
// them to the named columns; names match case-insensitively like DuckDB identifiers, and an
// unknown name is an error naming `function_name` instead of a silent miss.
static vector<pair<string, string>> IntrospectColumns(ClientContext &context, Connection &con,
                                                       const string &function_name, const string &table_name,
                                                       const vector<string> &filter) {
	vector<pair<string, string>> result;

	// Bind in the caller's context first: a missing table or column is reported by name
	// ("<fn>: table 't' does not exist"), not as an error of the internal query below
	RequireRelationColumns(context, function_name, table_name, filter);

	string sql = "SELECT * FROM query_table('" + EscapeStringLiteral(table_name) + "') LIMIT 0";

	auto res = con.Query(sql);
	if (res->HasError()) {
		auto cause = res->GetErrorObject().RawMessage();
		throw BinderException("%s: cannot read table '%s': %s", function_name, table_name,
		                      cause.substr(0, cause.find('\n')));
	}

	auto res_names = duckdb_compat::ResultNames(*res);
	vector<string> available_names(res_names.begin(), res_names.end());
	vector<bool> selected(available_names.size(), filter.empty());
	for (auto idx : MatchColumnNames(function_name, table_name, available_names, filter)) {
		selected[idx] = true;
	}
	for (idx_t i = 0; i < available_names.size(); i++) {
		if (!selected[i]) {
			continue;
		}
		result.push_back({available_names[i], duckdb_compat::ResultTypes(*res)[i].ToString()});
	}

	return result;
}

//===--------------------------------------------------------------------===//
// profile_summary — bind_replace, pure SQL
//===--------------------------------------------------------------------===//

static int64_t ComputeTotalNulls(Connection &con, const string &table_name,
                                  const vector<pair<string, string>> &columns) {
	if (columns.empty()) {
		return 0;
	}
	string tbl = EscapeStringLiteral(table_name);
	string sql = "SELECT ";
	bool first = true;
	for (auto &[col_name, col_type] : columns) {
		if (!first) {
			sql += " + ";
		}
		first = false;
		string ec = EscapeIdentifier(col_name);
		sql += "COALESCE(SUM(CASE WHEN " + ec + " IS NULL THEN 1 ELSE 0 END), 0)";
	}
	sql += " AS total_nulls FROM query_table('" + tbl + "')";

	auto res = con.Query(sql);
	if (res->HasError()) {
		AnofoxTrace(AnofoxLogLevel::Warn,
		            "profile_summary: ComputeTotalNulls failed: " + res->GetError());
		return 0;
	}
	auto chunk = res->Fetch();
	if (!chunk || chunk->size() == 0) {
		return 0;
	}
	return chunk->GetValue(0, 0).GetValue<int64_t>();
}

static string GenerateSummarySQL(const string &table_name, int64_t total_nulls,
                                  int64_t complex_columns, int64_t column_count,
                                  int64_t numeric_columns, int64_t string_columns,
                                  int64_t temporal_columns, int64_t boolean_columns,
                                  int64_t other_columns) {
	string tbl = EscapeStringLiteral(table_name);
	string tn_lit = std::to_string(total_nulls);
	string cc_lit = std::to_string(complex_columns);
	string col_count_lit = std::to_string(column_count);
	string num_count_lit = std::to_string(numeric_columns);
	string str_count_lit = std::to_string(string_columns);
	string tmp_count_lit = std::to_string(temporal_columns);
	string bool_count_lit = std::to_string(boolean_columns);
	string other_count_lit = std::to_string(other_columns);

	// estimated_memory_bytes: rough approximation as row_count * column_count * 8.
	// Assumes an average of 8 bytes per cell across all column types.
	string estimated_bytes_sql =
	    "CAST(r.row_count * " + col_count_lit + " * 8 AS BIGINT)";

	return "WITH __anofox_row_stats AS ("
	       "  SELECT COUNT(*) AS row_count FROM query_table('" + tbl + "')"
	       "),"
	       "__anofox_dup_stats AS ("
	       "  SELECT COALESCE(SUM(cnt - 1), 0) AS duplicate_row_count"
	       "  FROM (SELECT COUNT(*) AS cnt, * FROM query_table('" + tbl + "') GROUP BY ALL)"
	       ")"
	       "SELECT"
	       "  CAST(r.row_count AS BIGINT) AS row_count,"
	       "  " + col_count_lit + "::BIGINT AS column_count,"
	       "  " + num_count_lit + "::BIGINT AS numeric_columns,"
	       "  " + str_count_lit + "::BIGINT AS string_columns,"
	       "  " + tmp_count_lit + "::BIGINT AS temporal_columns,"
	       "  " + bool_count_lit + "::BIGINT AS boolean_columns,"
	       "  " + cc_lit + "::BIGINT AS complex_columns,"
	       "  " + other_count_lit + "::BIGINT AS other_columns,"
	       "  " + tn_lit + "::BIGINT AS total_nulls,"
	       "  CASE WHEN r.row_count = 0 OR " + col_count_lit + " = 0 THEN 0.0"
	       "       ELSE CAST(" + tn_lit + " AS DOUBLE)"
	       "            / (CAST(r.row_count AS DOUBLE) * CAST(" + col_count_lit + " AS DOUBLE))"
	       "  END AS total_null_rate,"
	       "  CAST(d.duplicate_row_count AS BIGINT) AS duplicate_row_count,"
	       "  " + estimated_bytes_sql + " AS estimated_memory_bytes"
	       " FROM __anofox_row_stats r, __anofox_dup_stats d";
}

static unique_ptr<TableRef> ProfileSummaryBindReplace(ClientContext &context,
                                                       TableFunctionBindInput &input) {
	PostHogTelemetry::Instance().RecordFunctionCall("profile_summary");
	if (input.inputs.empty()) {
		throw BinderException("profile_summary requires 1 argument: table_name");
	}
	string table_name = RequireNonNullArgument(input, 0, "profile_summary", "table_name");
	RejectTempTable(context, "profile_summary", table_name);
	RejectUncommittedChanges(context, "profile_summary");

	AnofoxTrace(AnofoxLogLevel::Debug,
	            "profile: profile_summary introspecting '" + table_name + "'");

	// Open a sibling connection to introspect columns and compute null counts at bind time.
	auto con = OpenSiblingConnection(context);
	SiblingInterruptForwarder forward_interrupt(context, con);
	auto columns = IntrospectColumns(context, con, "profile_summary", table_name, {});

	int64_t column_count = 0;
	int64_t numeric_columns = 0;
	int64_t string_columns = 0;
	int64_t temporal_columns = 0;
	int64_t boolean_columns = 0;
	int64_t complex_columns = 0;
	// Every column lands in exactly one bucket, so the buckets add up to column_count:
	// types outside the named buckets (UUID, BIT, ENUM, JSON, ...) count as other
	int64_t other_columns = 0;
	for (auto &[col_name, col_type] : columns) {
		auto category = ClassifyColumn(col_type);
		column_count++;
		if (category == ColumnCategory::NUMERIC) {
			numeric_columns++;
		} else if (category == ColumnCategory::STRING) {
			string_columns++;
		} else if (category == ColumnCategory::TEMPORAL) {
			temporal_columns++;
		} else if (category == ColumnCategory::BOOLEAN) {
			boolean_columns++;
		}
		if (IsComplexCategory(category)) {
			complex_columns++;
		} else if (category == ColumnCategory::OTHER) {
			other_columns++;
		}
	}
	int64_t total_nulls = ComputeTotalNulls(con, table_name, columns);
	ThrowIfInterrupted(context);

	AnofoxTrace(AnofoxLogLevel::Debug,
	            "profile: total_nulls=" + std::to_string(total_nulls) +
	                " complex_columns=" + std::to_string(complex_columns));

	string sql = GenerateSummarySQL(table_name, total_nulls, complex_columns, column_count,
	                                numeric_columns, string_columns, temporal_columns,
	                                boolean_columns, other_columns);
	return ParseSubquery(sql, context, "Failed to parse profile_summary query");
}

//===--------------------------------------------------------------------===//
// profile_table — bind+init+execute
//===--------------------------------------------------------------------===//

struct ProfileTableBindData : public TableFunctionData {
	string table_name;
	// The profiled columns (name, type), resolved and validated at bind time
	vector<pair<string, string>> columns;
	int64_t sample_size;
	bool exact;

	ProfileTableBindData(string tbl, vector<pair<string, string>> cols, int64_t sample, bool exact_mode)
	    : table_name(std::move(tbl)), columns(std::move(cols)), sample_size(sample),
	      exact(exact_mode) {}
};

struct ProfileTableGlobalState : public GlobalTableFunctionState {
	bool executed = false;
	idx_t current_row = 0;
	vector<vector<Value>> rows;
};

static LogicalType GetTopValuesType() {
	child_list_t<LogicalType> struct_fields;
	struct_fields.push_back({"value", LogicalType(LogicalTypeId::VARCHAR)});
	struct_fields.push_back({"count", LogicalType(LogicalTypeId::BIGINT)});
	return LogicalType::LIST(LogicalType::STRUCT(struct_fields));
}

static unique_ptr<FunctionData> ProfileTableBind(ClientContext &context,
                                                  TableFunctionBindInput &input,
                                                  vector<LogicalType> &return_types,
                                                  duckdb_compat::BindNames &names) {
	PostHogTelemetry::Instance().RecordFunctionCall("profile_table");
	if (input.inputs.empty()) {
		throw BinderException("profile_table requires at least 1 argument: table_name");
	}

	string table_name = RequireNonNullArgument(input, 0, "profile_table", "table_name");
	RejectTempTable(context, "profile_table", table_name);
	RejectUncommittedChanges(context, "profile_table");

	vector<string> columns;
	if (input.inputs.size() > 1 && !input.inputs[1].IsNull() &&
	    input.inputs[1].type().id() == LogicalTypeId::LIST) {
		auto &list_children = ListValue::GetChildren(input.inputs[1]);
		for (auto &child : list_children) {
			if (!child.IsNull()) {
				columns.push_back(child.ToString());
			}
		}
	}

	int64_t sample_size = 1'000'000;
	if (input.inputs.size() > 2 && !input.inputs[2].IsNull()) {
		sample_size = input.inputs[2].GetValue<int64_t>();
		if (sample_size <= 0) {
			throw BinderException("sample_size must be positive");
		}
	}

	bool exact = false;
	if (input.inputs.size() > 3 && !input.inputs[3].IsNull()) {
		exact = input.inputs[3].GetValue<bool>();
	}

	// Output schema — 29 columns
	names.emplace_back("column_name");        return_types.emplace_back(LogicalType(LogicalTypeId::VARCHAR));
	names.emplace_back("column_type");        return_types.emplace_back(LogicalType(LogicalTypeId::VARCHAR));
	names.emplace_back("row_count");          return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
	names.emplace_back("null_count");         return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
	names.emplace_back("null_rate");          return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
	names.emplace_back("distinct_count");     return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
	names.emplace_back("distinct_rate");      return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
	names.emplace_back("min_val");            return_types.emplace_back(LogicalType(LogicalTypeId::VARCHAR));
	names.emplace_back("max_val");            return_types.emplace_back(LogicalType(LogicalTypeId::VARCHAR));
	names.emplace_back("mean");               return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
	names.emplace_back("median");             return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
	names.emplace_back("stddev");             return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
	names.emplace_back("p25");                return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
	names.emplace_back("p75");                return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
	names.emplace_back("skewness");           return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
	names.emplace_back("kurtosis");           return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
	names.emplace_back("top_values");         return_types.emplace_back(GetTopValuesType());
	names.emplace_back("avg_length");         return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
	names.emplace_back("min_length");         return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
	names.emplace_back("max_length");         return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
	names.emplace_back("pattern_summary");    return_types.emplace_back(LogicalType(LogicalTypeId::VARCHAR));
	names.emplace_back("is_unique");          return_types.emplace_back(LogicalType(LogicalTypeId::BOOLEAN));
	names.emplace_back("is_constant");        return_types.emplace_back(LogicalType(LogicalTypeId::BOOLEAN));
	names.emplace_back("zero_count");         return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
	names.emplace_back("negative_count");     return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
	names.emplace_back("is_sampled");         return_types.emplace_back(LogicalType(LogicalTypeId::BOOLEAN));
	names.emplace_back("actual_sample_size"); return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
	names.emplace_back("nan_count");          return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
	names.emplace_back("inf_count");          return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));

	// Resolve the table and the requested columns now: an unknown table or column is a bind
	// error, raised before the result (and its header) is produced
	auto con = OpenSiblingConnection(context);
	SiblingInterruptForwarder forward_interrupt(context, con);
	auto resolved_columns = IntrospectColumns(context, con, "profile_table", table_name, columns);

	return make_uniq<ProfileTableBindData>(table_name, std::move(resolved_columns), sample_size, exact);
}

static unique_ptr<GlobalTableFunctionState> ProfileTableInit(ClientContext &,
                                                              TableFunctionInitInput &) {
	return make_uniq<ProfileTableGlobalState>();
}

// The bound (SumOverflowRiskSQL) for the exact AVG of a column of type `col_type`, and for the
// spread of a DECIMAL's exact centring, not to overflow; empty for a type whose sum cannot
// overflow (AggregateOverflowBoundSQL)
static string ProfileOverflowBoundSQL(const string &col_type) {
	auto upper = StringUtil::Upper(col_type);
	if (upper == "HUGEINT") {
		return AggregateOverflowBoundSQL("SUM", LogicalType(LogicalTypeId::HUGEINT));
	}
	// DECIMAL(width,scale) as LogicalType::ToString renders it
	auto open = upper.find('(');
	auto comma = upper.find(',');
	auto close = upper.find(')');
	if (!StringUtil::StartsWith(upper, "DECIMAL(") || comma == string::npos || close == string::npos ||
	    close < comma) {
		return string();
	}
	try {
		auto width = std::stoi(upper.substr(open + 1, comma - open - 1));
		auto scale = std::stoi(upper.substr(comma + 1, close - comma - 1));
		return AggregateOverflowBoundSQL("SUM", LogicalType::DECIMAL(static_cast<uint8_t>(width),
		                                                             static_cast<uint8_t>(scale)));
	} catch (std::exception &) {
		return string();
	}
}

// Trace the statistics profile_table reports as NULL because they would overflow (see
// ProfileOverflowBoundSQL); `row` is one result row of BuildColumnProfileSQL
static void TraceOverflowedStatistics(const vector<Value> &row) {
	const auto column_type = row[1].ToString();
	if (ProfileOverflowBoundSQL(column_type).empty()) {
		return;
	}
	const int64_t values = row[2].GetValue<int64_t>() - row[3].GetValue<int64_t>();
	vector<string> overflowed;
	if (values > 0 && row[9].IsNull()) {
		overflowed.push_back("mean");
	}
	if (values > 1 && row[11].IsNull()) {
		overflowed.push_back("stddev, skewness, kurtosis");
	}
	if (!overflowed.empty()) {
		AnofoxTrace(AnofoxLogLevel::Warn, "profile_table: " + StringUtil::Join(overflowed, ", ") + " of column '" +
		                                      row[0].ToString() + "' (" + column_type +
		                                      ") would overflow the exact sum; reported as NULL");
	}
}

static string BuildColumnProfileSQL(const string &col_name, const string &col_type,
                                    ColumnCategory cat, bool is_sampled,
                                    int64_t actual_sample_size) {
	string ec = EscapeIdentifier(col_name);
	string is_sampled_str = is_sampled ? "TRUE" : "FALSE";
	string sample_size_str = std::to_string(actual_sample_size);
	string col_name_lit = "'" + EscapeStringLiteral(col_name) + "'";
	string col_type_lit = "'" + EscapeStringLiteral(col_type) + "'";

	bool is_complex = IsComplexCategory(cat);
	string upper_type = StringUtil::Upper(col_type);
	// A BLOB is profiled as bytes: its length is the byte count, and it has no text pattern
	// (its VARCHAR cast is the escaped text '\xAA', four characters for one byte)
	bool is_blob = upper_type == "BLOB";

	// Values shown as text (min_val, max_val, top_values) in the column's DuckDB rendering, with
	// two exceptions so the same table gives the same profile in every session:
	// - TIMESTAMP WITH TIME ZONE in UTC ('2026-03-02 08:15:00+00'), whatever the session
	//   TimeZone, as run_checks and the diff functions report it; +-infinity stays as it is.
	// - INTERVAL with whole days carried out of the time part ('5 days' instead of '120:00:00',
	//   which a pandas timedelta or an epoch difference produce). DuckDB compares 24 hours equal
	//   to 1 day, so this is the same value; months and the remaining time keep their sign.
	auto display_sql = [&](const string &expr) -> string {
		if (upper_type == "TIMESTAMP WITH TIME ZONE") {
			return "CASE WHEN isfinite(" + expr + ") THEN " +
			       UtcTextSQL(expr, LogicalType(LogicalTypeId::TIMESTAMP_TZ)) + " ELSE CAST(" + expr +
			       " AS VARCHAR) END";
		}
		if (upper_type == "INTERVAL") {
			string whole_days = "(datepart('hour', " + expr + ") // 24)";
			return "CAST(" + expr + " - to_hours(" + whole_days + " * 24) + to_days(CAST(" + whole_days +
			       " AS INTEGER)) AS VARCHAR)";
		}
		return "CAST(" + expr + " AS VARCHAR)";
	};

	// Numeric stats — only for numeric columns
	auto num_dbl = [&](const string &expr) -> string {
		return (cat == ColumnCategory::NUMERIC) ? expr : "NULL::DOUBLE";
	};
	auto num_bint = [&](const string &expr) -> string {
		return (cat == ColumnCategory::NUMERIC) ? expr : "NULL::BIGINT";
	};

	// Moments and percentiles over the finite values only: one NaN would turn the mean into
	// NaN, and SKEWNESS/KURTOSIS/STDDEV_SAMP raise "out of range" on NaN/Inf, failing the
	// whole profile. NaN and Inf values are counted in nan_count / inf_count instead.
	string dbl = "TRY_CAST(" + ec + " AS DOUBLE)";
	string finite = "(CASE WHEN isfinite(" + dbl + ") THEN " + dbl + " END)";
	string mean_sql    = num_dbl("AVG(" + finite + ")");
	string median_sql  = num_dbl("MEDIAN(" + finite + ")");
	string stddev_sql  = num_dbl("STDDEV_SAMP(" + finite + ")");
	string p25_sql     = num_dbl("PERCENTILE_CONT(0.25) WITHIN GROUP (ORDER BY " + finite + ")");
	string p75_sql     = num_dbl("PERCENTILE_CONT(0.75) WITHIN GROUP (ORDER BY " + finite + ")");
	string skewness_sql = num_dbl("SKEWNESS(" + finite + ")");
	string kurtosis_sql = num_dbl("KURTOSIS(" + finite + ")");
	// Integer and DECIMAL columns (always finite) are exact above 2^53 only before the DOUBLE
	// cast: the mean and quantiles are taken on the column itself, and the spread and shape
	// statistics on the exact differences to a reference value (ExactCenteringType), so
	// 9007199254740992 and 9007199254740993 do not collapse into a constant column.
	string centering_type = cat == ColumnCategory::NUMERIC ? ExactCenteringType(col_type) : "";
	if (!centering_type.empty()) {
		string centred =
		    CenteredDoubleSQL(ec, centering_type, "(SELECT " + CenteringReferenceSQL(ec, centering_type) + " FROM __anofox_src)");
		mean_sql = "CAST(AVG(" + ec + ") AS DOUBLE)";
		median_sql = "CAST(MEDIAN(" + ec + ") AS DOUBLE)";
		p25_sql = "CAST(PERCENTILE_CONT(0.25) WITHIN GROUP (ORDER BY " + ec + ") AS DOUBLE)";
		p75_sql = "CAST(PERCENTILE_CONT(0.75) WITHIN GROUP (ORDER BY " + ec + ") AS DOUBLE)";
		stddev_sql = "STDDEV_SAMP(" + centred + ")";
		skewness_sql = "SKEWNESS(" + centred + ")";
		kurtosis_sql = "KURTOSIS(" + centred + ")";
	}
	// SUM-based statistics of a HUGEINT or wide DECIMAL column (ProfileOverflowBoundSQL): where
	// the exact sum (mean) or the exact differences (spread and shape of a DECIMAL) could leave
	// their type, the statistic is NULL instead of an Out of Range error failing the profile
	string overflow_bound = cat == ColumnCategory::NUMERIC ? ProfileOverflowBoundSQL(col_type) : "";
	if (!overflow_bound.empty()) {
		string safe_sum = "(SELECT NOT " + SumOverflowRiskSQL(ec, overflow_bound) + " FROM __anofox_src)";
		mean_sql = "CAST(AVG(CASE WHEN " + safe_sum + " THEN " + ec + " END) AS DOUBLE)";
		if (StringUtil::StartsWith(centering_type, "DECIMAL")) {
			string safe_range = "(SELECT COALESCE(MAX(CAST(" + ec + " AS DOUBLE)) - MIN(CAST(" + ec +
			                    " AS DOUBLE)), 0) < " + overflow_bound + " FROM __anofox_src)";
			string centred = CenteredDoubleSQL("(CASE WHEN " + safe_range + " THEN " + ec + " END)", centering_type,
			                                   "(SELECT " + CenteringReferenceSQL(ec, centering_type) + " FROM __anofox_src)");
			stddev_sql = "STDDEV_SAMP(" + centred + ")";
			skewness_sql = "SKEWNESS(" + centred + ")";
			kurtosis_sql = "KURTOSIS(" + centred + ")";
		}
	}
	string nan_sql = num_bint("CAST(COUNT(*) FILTER (WHERE isnan(" + dbl + ")) AS BIGINT)");
	string inf_sql = num_bint("CAST(COUNT(*) FILTER (WHERE isinf(" + dbl + ")) AS BIGINT)");

	// min_val / max_val — guard against MIN/MAX on complex types (undefined ordering). Numeric
	// columns take the finite values only: DuckDB orders NaN above +Inf, so MAX would be 'nan'.
	// The value keeps its own type (DECIMAL scale, integer) in the VARCHAR rendering.
	string min_max_input = (cat == ColumnCategory::NUMERIC) ? "(CASE WHEN isfinite(" + dbl + ") THEN " + ec + " END)" : ec;
	string min_val_sql = is_complex ? "NULL::VARCHAR" : display_sql("MIN(" + min_max_input + ")");
	string max_val_sql = is_complex ? "NULL::VARCHAR" : display_sql("MAX(" + min_max_input + ")");

	// distinct_count — cast complex types to VARCHAR for GROUP BY consistency
	string dc = is_complex ? "CAST(" + ec + " AS VARCHAR)" : ec;

	// Length stats — string, list (element count), map (cardinality), others NULL
	string avg_len_sql, min_len_sql, max_len_sql;
	if (is_blob) {
		avg_len_sql = "AVG(octet_length(" + ec + "))";
		min_len_sql = "CAST(MIN(octet_length(" + ec + ")) AS BIGINT)";
		max_len_sql = "CAST(MAX(octet_length(" + ec + ")) AS BIGINT)";
	} else if (cat == ColumnCategory::STRING) {
		avg_len_sql = "AVG(LENGTH(CAST(" + ec + " AS VARCHAR)))";
		min_len_sql = "CAST(MIN(LENGTH(CAST(" + ec + " AS VARCHAR))) AS BIGINT)";
		max_len_sql = "CAST(MAX(LENGTH(CAST(" + ec + " AS VARCHAR))) AS BIGINT)";
	} else if (cat == ColumnCategory::LIST) {
		avg_len_sql = "AVG(len(" + ec + "))";
		min_len_sql = "CAST(MIN(len(" + ec + ")) AS BIGINT)";
		max_len_sql = "CAST(MAX(len(" + ec + ")) AS BIGINT)";
	} else if (cat == ColumnCategory::MAP_TYPE) {
		avg_len_sql = "AVG(cardinality(" + ec + "))";
		min_len_sql = "CAST(MIN(cardinality(" + ec + ")) AS BIGINT)";
		max_len_sql = "CAST(MAX(cardinality(" + ec + ")) AS BIGINT)";
	} else {
		avg_len_sql = "NULL::DOUBLE";
		min_len_sql = "NULL::BIGINT";
		max_len_sql = "NULL::BIGINT";
	}

	// Pattern summary — string columns use regex detection; complex types get fixed literals
	string pattern_sql = "NULL::VARCHAR";
	if (cat == ColumnCategory::STRING && !is_blob) {
		auto regex_frac = [&](const string &regex) -> string {
			return "SUM(CASE WHEN REGEXP_MATCHES(CAST(" + ec + " AS VARCHAR), '" + regex +
			       "') THEN 1 ELSE 0 END) * 1.0 / NULLIF(COUNT(" + ec + "), 0) >= 0.8";
		};
		// Phone check: use the phonenumber_is_valid scalar function to detect phone columns.
		// >= 80% of non-null values must parse as valid phone numbers.
		string phone_frac =
		    "SUM(CASE WHEN anofox_tab_phonenumber_is_valid(CAST(" + ec + " AS VARCHAR), 'US') = true"
		    " THEN 1 ELSE 0 END) * 1.0 / NULLIF(COUNT(" + ec + "), 0) >= 0.8";
		pattern_sql =
		    "CASE"
		    " WHEN " + regex_frac("^[a-zA-Z0-9._%+\\-]+@[a-zA-Z0-9.\\-]+[.][a-zA-Z]{2,}$") +
		    " THEN 'email'"
		    " WHEN " + phone_frac +
		    " THEN 'phone'"
		    " WHEN " + regex_frac(PROFILE_UUID_PATTERN) +
		    " THEN 'uuid'"
		    " WHEN " + regex_frac(PROFILE_URL_PATTERN) +
		    " THEN 'url'"
		    " WHEN " + regex_frac("^[0-9]{1,3}[.][0-9]{1,3}[.][0-9]{1,3}[.][0-9]{1,3}$") +
		    " THEN 'ip_address'"
		    " WHEN " + regex_frac(PROFILE_DATE_PATTERN) +
		    " THEN 'iso_date'"
		    " WHEN " + regex_frac(PROFILE_NUMERIC_PATTERN) +
		    " THEN 'numeric_string'"
		    " ELSE 'mixed'"
		    " END";
	} else if (cat == ColumnCategory::LIST) {
		pattern_sql = "'list'";
	} else if (cat == ColumnCategory::MAP_TYPE) {
		pattern_sql = "'map'";
	} else if (cat == ColumnCategory::STRUCT_TYPE) {
		pattern_sql = "'struct'";
	} else if (cat == ColumnCategory::UNION_TYPE) {
		pattern_sql = "'union'";
	}

	// Zero / negative counts — numeric only
	string zero_sql = num_bint(
	    "CAST(COALESCE(SUM(CASE WHEN TRY_CAST(" + ec + " AS DOUBLE) = 0 THEN 1 ELSE 0 END), 0)"
	    " AS BIGINT)");
	string neg_sql = num_bint(
	    "CAST(COALESCE(SUM(CASE WHEN TRY_CAST(" + ec + " AS DOUBLE) < 0 THEN 1 ELSE 0 END), 0)"
	    " AS BIGINT)");

	// top_values — values are grouped and ordered in the column's own type, then shown as
	// VARCHAR; ties in count are ordered by value (9 before 10, not '10' before '9') so the
	// result is deterministic. Numeric columns list finite values only (NaN/Inf are in
	// nan_count / inf_count)
	string top_val_filter = (cat == ColumnCategory::NUMERIC) ? "isfinite(" + dbl + ")" : ec + " IS NOT NULL";
	string top_val_sql =
	    "(SELECT LIST({'value': " + display_sql("v") + ", 'count': cnt} ORDER BY cnt DESC, v)"
	    " FROM (SELECT " + ec + " AS v, COUNT(*) AS cnt FROM __anofox_src"
	    "       WHERE " + top_val_filter +
	    "       GROUP BY " + ec +
	    "       ORDER BY cnt DESC, v LIMIT 5))";

	return "SELECT"
	       " " + col_name_lit + " AS column_name,"
	       " " + col_type_lit + " AS column_type,"
	       " CAST(COUNT(*) AS BIGINT) AS row_count,"
	       " CAST(COALESCE(SUM(CASE WHEN " + ec + " IS NULL THEN 1 ELSE 0 END), 0) AS BIGINT)"
	       " AS null_count,"
	       " CAST(COALESCE(SUM(CASE WHEN " + ec + " IS NULL THEN 1 ELSE 0 END), 0) AS DOUBLE)"
	       " / NULLIF(CAST(COUNT(*) AS DOUBLE), 0) AS null_rate,"
	       " CAST(COUNT(DISTINCT " + dc + ") AS BIGINT) AS distinct_count,"
	       " CAST(COUNT(DISTINCT " + dc + ") AS DOUBLE)"
	       " / NULLIF(CAST(COUNT(*) AS DOUBLE), 0) AS distinct_rate,"
	       " " + min_val_sql + " AS min_val,"
	       " " + max_val_sql + " AS max_val,"
	       " " + mean_sql + " AS mean,"
	       " " + median_sql + " AS median,"
	       " " + stddev_sql + " AS stddev,"
	       " " + p25_sql + " AS p25,"
	       " " + p75_sql + " AS p75,"
	       " " + skewness_sql + " AS skewness,"
	       " " + kurtosis_sql + " AS kurtosis,"
	       " " + top_val_sql + " AS top_values,"
	       " " + avg_len_sql + " AS avg_length,"
	       " " + min_len_sql + " AS min_length,"
	       " " + max_len_sql + " AS max_length,"
	       " " + pattern_sql + " AS pattern_summary,"
	       " (CAST(COUNT(DISTINCT " + dc + ") AS BIGINT)"
	       "  = CAST(COUNT(" + ec + ") AS BIGINT)) AS is_unique,"
	       " (COUNT(DISTINCT " + dc + ") <= 1) AS is_constant,"
	       " " + zero_sql + " AS zero_count,"
	       " " + neg_sql + " AS negative_count,"
	       " " + is_sampled_str + "::BOOLEAN AS is_sampled,"
	       " " + sample_size_str + "::BIGINT AS actual_sample_size,"
	       " " + nan_sql + " AS nan_count,"
	       " " + inf_sql + " AS inf_count"
	       " FROM __anofox_src";
}

static string BuildProfileTableSQL(const string &table_name,
                                   const vector<pair<string, string>> &columns,
                                   bool is_sampled, int64_t actual_sample_size,
                                   int64_t sample_size) {
	string tbl = EscapeStringLiteral(table_name);
	string sql = "WITH __anofox_src AS (SELECT * FROM query_table('" + tbl + "')";
	if (is_sampled) {
		// REPEATABLE needs an explicit sampling method; "USING SAMPLE n ROWS REPEATABLE (s)" is a syntax error
		sql += " USING SAMPLE reservoir(" + std::to_string(sample_size) + " ROWS) REPEATABLE (42)";
	}
	sql += ")";

	bool first = true;
	for (auto &[col_name, col_type] : columns) {
		if (!first) {
			sql += "\nUNION ALL\n";
		}
		first = false;
		ColumnCategory cat = ClassifyColumn(col_type);
		sql += BuildColumnProfileSQL(col_name, col_type, cat, is_sampled, actual_sample_size);
	}

	return sql;
}

static void ProfileTableExecute(ClientContext &context, TableFunctionInput &data_p,
                                 DataChunk &output) {
	auto &bind_data = data_p.bind_data->Cast<ProfileTableBindData>();
	auto &state = data_p.global_state->Cast<ProfileTableGlobalState>();

	if (!state.executed) {
		state.executed = true;

		AnofoxTrace(AnofoxLogLevel::Debug,
		            "profile_table: scanning '" + bind_data.table_name + "' (filter_cols=" +
		                std::to_string(bind_data.columns.size()) +
		                ", sample_size=" + std::to_string(bind_data.sample_size) +
		                ", exact=" + (bind_data.exact ? "true" : "false") + ")");

		// Checked at bind time too, but a prepared statement can be bound long before it runs
		RejectTempTable(context, "profile_table", bind_data.table_name);
		RejectUncommittedChanges(context, "profile_table");
		auto con = OpenSiblingConnection(context);
		SiblingInterruptForwarder forward_interrupt(context, con);

		// Determine actual row count to decide if sampling is needed
		int64_t actual_row_count = 0;
		{
			auto count_res = con.Query(
			    "SELECT COUNT(*) FROM query_table('" +
			    EscapeStringLiteral(bind_data.table_name) + "')");
			if (!count_res->HasError()) {
				auto chunk = count_res->Fetch();
				if (chunk && chunk->size() > 0) {
					actual_row_count = chunk->GetValue(0, 0).GetValue<int64_t>();
				}
			}
		}

		bool is_sampled = !bind_data.exact && actual_row_count > bind_data.sample_size;
		int64_t actual_sample_size = is_sampled ? bind_data.sample_size : actual_row_count;

		auto &columns = bind_data.columns;
		if (columns.empty()) {
			return;
		}

		AnofoxTrace(AnofoxLogLevel::Debug,
		            "profile_table: profiling " + std::to_string(columns.size()) + " columns" +
		                (is_sampled
		                     ? " (sampled " + std::to_string(actual_sample_size) + " rows)"
		                     : " (full scan, " + std::to_string(actual_row_count) + " rows)"));

		// Build and execute profile SQL
		string profile_sql = BuildProfileTableSQL(bind_data.table_name, columns, is_sampled,
		                                          actual_sample_size, bind_data.sample_size);

		auto profile_res = con.Query(profile_sql);
		if (profile_res->HasError()) {
			ThrowIfInterrupted(context);
			throw InvalidInputException("profile_table query failed: %s",
			                           profile_res->GetError());
		}

		// Collect all rows into state
		while (true) {
			auto chunk = profile_res->Fetch();
			if (!chunk || chunk->size() == 0) {
				break;
			}
			for (idx_t row = 0; row < chunk->size(); row++) {
				vector<Value> row_vals;
				row_vals.reserve(chunk->ColumnCount());
				for (idx_t col = 0; col < chunk->ColumnCount(); col++) {
					row_vals.push_back(chunk->GetValue(col, row));
				}
				TraceOverflowedStatistics(row_vals);
				state.rows.push_back(std::move(row_vals));
			}
		}

		AnofoxTrace(AnofoxLogLevel::Info,
		            "profile_table: collected " + std::to_string(state.rows.size()) +
		                " column profiles");
	}

	// Return rows progressively
	idx_t count = 0;
	while (state.current_row < state.rows.size() && count < STANDARD_VECTOR_SIZE) {
		auto &row = state.rows[state.current_row];
		for (idx_t col = 0; col < (idx_t)row.size() && col < output.ColumnCount(); col++) {
			output.SetValue(col, count, row[col]);
		}
		state.current_row++;
		count++;
	}
	duckdb_compat::SetChildCardinality(output, count);
}

//===--------------------------------------------------------------------===//
// profile_correlations — bind+init+execute
//===--------------------------------------------------------------------===//

struct ProfileCorrelationsBindData : public TableFunctionData {
	string table_name;
	// The candidate columns (name, type), resolved and validated at bind time
	vector<pair<string, string>> columns;

	ProfileCorrelationsBindData(string tbl, vector<pair<string, string>> cols)
	    : table_name(std::move(tbl)), columns(std::move(cols)) {}
};

struct ProfileCorrelationsGlobalState : public GlobalTableFunctionState {
	bool executed = false;
	idx_t current_row = 0;
	vector<vector<Value>> rows;
};

static unique_ptr<FunctionData> ProfileCorrelationsBind(ClientContext &context,
                                                         TableFunctionBindInput &input,
                                                         vector<LogicalType> &return_types,
                                                         duckdb_compat::BindNames &names) {
	PostHogTelemetry::Instance().RecordFunctionCall("profile_correlations");
	if (input.inputs.empty()) {
		throw BinderException("profile_correlations requires at least 1 argument: table_name");
	}

	string table_name = RequireNonNullArgument(input, 0, "profile_correlations", "table_name");
	RejectTempTable(context, "profile_correlations", table_name);
	RejectUncommittedChanges(context, "profile_correlations");

	vector<string> columns;
	if (input.inputs.size() > 1 && !input.inputs[1].IsNull() &&
	    input.inputs[1].type().id() == LogicalTypeId::LIST) {
		auto &list_children = ListValue::GetChildren(input.inputs[1]);
		for (auto &child : list_children) {
			if (!child.IsNull()) {
				columns.push_back(child.ToString());
			}
		}
	}

	names.emplace_back("column_a"); return_types.emplace_back(LogicalType(LogicalTypeId::VARCHAR));
	names.emplace_back("column_b"); return_types.emplace_back(LogicalType(LogicalTypeId::VARCHAR));
	names.emplace_back("pearson");  return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
	names.emplace_back("spearman"); return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
	names.emplace_back("n");        return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));

	// Resolve the table and the requested columns at bind time (see profile_table)
	auto con = OpenSiblingConnection(context);
	SiblingInterruptForwarder forward_interrupt(context, con);
	auto resolved_columns = IntrospectColumns(context, con, "profile_correlations", table_name, columns);

	return make_uniq<ProfileCorrelationsBindData>(table_name, std::move(resolved_columns));
}

static unique_ptr<GlobalTableFunctionState> ProfileCorrelationsInit(ClientContext &,
                                                                     TableFunctionInitInput &) {
	return make_uniq<ProfileCorrelationsGlobalState>();
}

// Whether `expr`, a column, holds a finite number. NULL gives NULL, which a filter drops.
static string IsFiniteSQL(const string &expr) {
	return "isfinite(TRY_CAST(" + expr + " AS DOUBLE))";
}

// The rank of each value of `expr` with ties sharing the mean of their positions, as Spearman's
// rho needs it: RANK() is the first position of a group of equal values, and the group spans as
// many positions as it has rows. The peers are counted with a RANGE frame over the same ordering
// as RANK(), not with PARTITION BY: a hash partitioned window emits its rows in a varying order,
// and with it the floating-point sums of CORR would differ from run to run.
// The ranks are over the column itself: exact for large integers, the same order as the DOUBLE
// cast otherwise.
static string MidRankSQL(const string &expr) {
	return "(CAST(RANK() OVER (ORDER BY " + expr + ") AS DOUBLE) + (CAST(COUNT(*) OVER (ORDER BY " + expr +
	       " RANGE BETWEEN CURRENT ROW AND CURRENT ROW) AS DOUBLE) - 1.0) / 2.0)";
}

// For each numeric column, whether every value is finite (no NULL, NaN or Inf), from one scan
static vector<bool> FindCleanColumns(ClientContext &context, Connection &con, const string &table_name,
                                     const vector<string> &numeric_cols) {
	string sql = "SELECT ";
	for (idx_t i = 0; i < numeric_cols.size(); i++) {
		sql += (i > 0 ? ", " : "");
		sql += "CAST(COUNT(*) - COUNT(CASE WHEN " + IsFiniteSQL(EscapeIdentifier(numeric_cols[i])) +
		       " THEN 1 END) AS BIGINT)";
	}
	sql += " FROM query_table('" + EscapeStringLiteral(table_name) + "')";

	auto res = con.Query(sql);
	if (res->HasError()) {
		ThrowIfInterrupted(context);
		throw InvalidInputException("profile_correlations query failed: %s", res->GetError());
	}
	vector<bool> is_clean(numeric_cols.size(), false);
	auto chunk = res->Fetch();
	if (chunk && chunk->size() > 0) {
		for (idx_t i = 0; i < numeric_cols.size(); i++) {
			is_clean[i] = chunk->GetValue(i, 0).GetValue<int64_t>() == 0;
		}
	}
	return is_clean;
}

// The query for all pairs (i, j), i < j, of `numeric_cols`, in that order. `numeric_vals` holds
// the SQL of the columns' values as DOUBLE, evaluated against __anofox_src.
// A pair of two clean columns uses every row, so the ranks of a clean column are the same in all
// of its pairs: they are computed once, and one aggregation yields the coefficients of all clean
// pairs. The other pairs are ranked among the rows where both values are finite.
static string BuildCorrelationsSQL(const string &table_name, const vector<string> &numeric_cols,
                                   const vector<string> &numeric_vals, const vector<bool> &is_clean) {
	// Materialized: the reference values and every pair with a non-finite value read it again
	string sql = "WITH __anofox_src AS MATERIALIZED (SELECT ";
	for (idx_t i = 0; i < numeric_cols.size(); i++) {
		sql += (i > 0 ? ", " : "") + EscapeIdentifier(numeric_cols[i]);
	}
	sql += " FROM query_table('" + EscapeStringLiteral(table_name) + "'))";

	if (std::count(is_clean.begin(), is_clean.end(), true) >= 2) {
		string ranked, aggregates;
		for (idx_t i = 0; i < numeric_cols.size(); i++) {
			if (!is_clean[i]) {
				continue;
			}
			const auto a = std::to_string(i);
			ranked += (ranked.empty() ? "" : ", ") + numeric_vals[i] + " AS __v_" + a + ", " +
			          MidRankSQL(EscapeIdentifier(numeric_cols[i])) + " AS __r_" + a;
			for (idx_t j = i + 1; j < numeric_cols.size(); j++) {
				if (!is_clean[j]) {
					continue;
				}
				const auto b = std::to_string(j);
				aggregates += ", CORR(__v_" + a + ", __v_" + b + ") AS __p_" + a + "_" + b;
				aggregates += ", CORR(__r_" + a + ", __r_" + b + ") AS __s_" + a + "_" + b;
			}
		}
		sql += ", __anofox_clean_ranked AS (SELECT " + ranked + " FROM __anofox_src)";
		sql += ", __anofox_clean_agg AS MATERIALIZED (SELECT CAST(COUNT(*) AS BIGINT) AS __n" + aggregates +
		       " FROM __anofox_clean_ranked)";
	}

	bool first = true;
	for (idx_t i = 0; i < numeric_cols.size(); i++) {
		for (idx_t j = i + 1; j < numeric_cols.size(); j++) {
			sql += first ? "\n" : "\nUNION ALL\n";
			first = false;

			const auto pair_names = "'" + EscapeStringLiteral(numeric_cols[i]) + "' AS column_a, '" +
			                        EscapeStringLiteral(numeric_cols[j]) + "' AS column_b, ";
			// The coefficients are clamped to [-1, 1]: floating-point rounding can yield
			// 1.0000000000000002
			if (is_clean[i] && is_clean[j]) {
				const auto pair_suffix = std::to_string(i) + "_" + std::to_string(j);
				sql += "SELECT " + pair_names + ClampUnitSQL("__p_" + pair_suffix) + " AS pearson, " +
				       ClampUnitSQL("__s_" + pair_suffix) + " AS spearman, __n AS n FROM __anofox_clean_agg";
				continue;
			}

			const auto ea = EscapeIdentifier(numeric_cols[i]);
			const auto eb = EscapeIdentifier(numeric_cols[j]);
			sql += "SELECT " + pair_names + ClampUnitSQL("__p") + " AS pearson, " + ClampUnitSQL("__s") +
			       " AS spearman, __n AS n FROM ("
			       "SELECT CORR(__v_a, __v_b) AS __p, CORR(__r_a, __r_b) AS __s, CAST(COUNT(*) AS BIGINT) AS __n"
			       " FROM (SELECT " + numeric_vals[i] + " AS __v_a, " + numeric_vals[j] + " AS __v_b, " +
			       MidRankSQL(ea) + " AS __r_a, " + MidRankSQL(eb) + " AS __r_b FROM __anofox_src"
			       // finite pairs only: one NaN/Inf turns CORR into NaN
			       " WHERE " + IsFiniteSQL(ea) + " AND " + IsFiniteSQL(eb) + ") _corr_sub) _corr_pair";
		}
	}
	return sql;
}

static void ProfileCorrelationsExecute(ClientContext &context, TableFunctionInput &data_p,
                                        DataChunk &output) {
	auto &bind_data = data_p.bind_data->Cast<ProfileCorrelationsBindData>();
	auto &state = data_p.global_state->Cast<ProfileCorrelationsGlobalState>();

	if (!state.executed) {
		state.executed = true;

		AnofoxTrace(AnofoxLogLevel::Debug,
		            "profile_correlations: scanning '" + bind_data.table_name + "'");

		// Checked at bind time too, but a prepared statement can be bound long before it runs
		RejectTempTable(context, "profile_correlations", bind_data.table_name);
		RejectUncommittedChanges(context, "profile_correlations");
		auto con = OpenSiblingConnection(context);
		SiblingInterruptForwarder forward_interrupt(context, con);

		// The numeric columns among the resolved ones, with the SQL of their values as DOUBLE:
		// integer and DECIMAL columns as the exact difference to a reference value
		// (ExactCenteringType), so values above 2^53 stay distinct; Pearson's r does not
		// change under the shift
		vector<string> numeric_cols;
		vector<string> numeric_vals;
		for (auto &[name, type] : bind_data.columns) {
			if (ClassifyColumn(type) == ColumnCategory::NUMERIC) {
				string ec = EscapeIdentifier(name);
				auto centering_type = ExactCenteringType(type);
				numeric_cols.push_back(name);
				numeric_vals.push_back(centering_type.empty()
				                           ? "TRY_CAST(" + ec + " AS DOUBLE)"
				                           : CenteredDoubleSQL(ec, centering_type,
				                                               "(SELECT " + CenteringReferenceSQL(ec, centering_type) +
				                                                   " FROM __anofox_src)"));
			}
		}

		if (numeric_cols.size() < 2) {
			AnofoxTrace(AnofoxLogLevel::Debug,
			            "profile_correlations: fewer than 2 numeric columns, skipping");
			return;
		}

		// One transaction for both queries: a commit in between could add a NULL or NaN to a column
		// that was found clean. It ends with the connection if a query fails.
		con.BeginTransaction();
		const auto is_clean = FindCleanColumns(context, con, bind_data.table_name, numeric_cols);
		AnofoxTrace(AnofoxLogLevel::Debug,
		            "profile_correlations: " +
		                std::to_string(std::count(is_clean.begin(), is_clean.end(), true)) + " of " +
		                std::to_string(numeric_cols.size()) + " numeric columns have only finite values");

		auto corr_res = con.Query(
		    BuildCorrelationsSQL(bind_data.table_name, numeric_cols, numeric_vals, is_clean));
		if (corr_res->HasError()) {
			ThrowIfInterrupted(context);
			throw InvalidInputException("profile_correlations query failed: %s",
			                           corr_res->GetError());
		}

		while (true) {
			auto chunk = corr_res->Fetch();
			if (!chunk || chunk->size() == 0) {
				break;
			}
			for (idx_t row = 0; row < chunk->size(); row++) {
				vector<Value> row_vals;
				for (idx_t col = 0; col < chunk->ColumnCount(); col++) {
					row_vals.push_back(chunk->GetValue(col, row));
				}
				state.rows.push_back(std::move(row_vals));
			}
		}
		con.Commit();

		AnofoxTrace(AnofoxLogLevel::Info,
		            "profile_correlations: computed " + std::to_string(state.rows.size()) +
		                " pairs");
	}

	idx_t count = 0;
	while (state.current_row < state.rows.size() && count < STANDARD_VECTOR_SIZE) {
		auto &row = state.rows[state.current_row];
		for (idx_t col = 0; col < (idx_t)row.size() && col < output.ColumnCount(); col++) {
			output.SetValue(col, count, row[col]);
		}
		state.current_row++;
		count++;
	}
	duckdb_compat::SetChildCardinality(output, count);
}

// Resolve only catalog metadata here. Input rows are read exclusively by the replacement
// query in the caller's transaction. decide's model registry is database-scoped; inspecting
// decide_models does not load weights. Resolve the caller's setting before opening the
// metadata connection, since a sibling has its own session settings.
static string ResolveSemanticModel(ClientContext &context, const Value &requested, bool allow_remote, const string &caller = "profile_semantic_types") {
	RequireDecideFunction(context, "decide_choice_distribution", caller,
	                      " Or pass use_decide := false to use tabular's validators only.");
	if (!requested.IsNull() && requested.ToString().empty()) {
		throw BinderException(caller + ": model must not be empty; omit model to use the default");
	}
	Value model = requested;
	if (model.IsNull()) {
		context.TryGetCurrentSetting("anofox_decide_model", model);
	}
	auto con = OpenSiblingConnection(context);
	auto catalog = con.Query("SELECT model, provider, mode, is_default FROM decide_models()");
	if (catalog->HasError()) {
		throw BinderException(caller + ": cannot inspect decide model catalog: " + catalog->GetError() +
		                      "; update anofox_decide (requires decide_models() with provider/mode columns) "
		                      "or pass use_decide := false");
	}
	while (auto chunk = catalog->Fetch()) {
		for (idx_t row = 0; row < chunk->size(); ++row) {
			const auto id = chunk->GetValue(0, row).ToString();
			const bool is_default = !chunk->GetValue(3, row).IsNull() && chunk->GetValue(3, row).GetValue<bool>();
			if ((!model.IsNull() && !model.ToString().empty()) ? id != model.ToString() : !is_default) {
				continue;
			}
			const auto provider = chunk->GetValue(1, row).ToString();
			const auto mode = chunk->GetValue(2, row).ToString();
			// Fail closed for future/unknown providers as well as today's hosted providers.
			if (!allow_remote && (chunk->GetValue(2, row).IsNull() || mode == "remote" ||
			                      (provider != "local" && provider != "stub"))) {
				throw BinderException(caller + ": model '" + id +
				                      "' runs remotely; pass allow_remote := true to send sampled values to it");
			}
			AnofoxTrace(AnofoxLogLevel::Debug, caller + ": model='" + id + "', provider='" + provider + "'");
			return id;
		}
	}
	if (model.IsNull() || model.ToString().empty()) {
		throw BinderException(caller + ": no decide model selected; pass model := '<name>' "
		                      "or SET anofox_decide_model (see decide_models())");
	}
	throw BinderException(caller + ": model '" + model.ToString() + "' is not in decide_models()");
}

static string SemanticLiteral(const string &value) {
	return "'" + EscapeSqlStringLiteral(value) + "'";
}

// The UUID, URL and lexical expressions also used by profile_table. Lexical matches
// are evidence only here; even an entirely numeric VARCHAR remains eligible for decide.
static string SemanticRegex(const string &value, const string &pattern) {
	return "regexp_matches(" + value + ", " + SemanticLiteral(pattern) + ")";
}

static string SemanticColumnSQL(const string &table_name, const ResolvedColumn &column, int64_t sample_size,
                                const string &labels, bool use_decide, bool allow_remote, const string &model,
                                const string &region, idx_t ordinal) {
	const vector<string> names = {"iban", "vat_id", "email", "uuid", "url", "phone"};
	const vector<string> validators = {
	    "anofox_tab_pii_is_valid_iban(value)", "anofox_tab_vat_is_valid(value)",
	    "anofox_tab_email_is_valid(value, 'regex')",
	    SemanticRegex("value", PROFILE_UUID_PATTERN),
	    SemanticRegex("value", PROFILE_URL_PATTERN),
	    "anofox_tab_phonenumber_is_valid(value, " + SemanticLiteral(region) + ")"};
	string aggregates, winner = "CASE", keys, shares;
	for (idx_t i = 0; i < names.size(); ++i) {
		const string rate = "__rate_" + std::to_string(i);
		string veto;
		if (names[i] == "phone") {
			veto = SemanticRegex("value", PROFILE_DATE_PATTERN) + " OR " +
			       SemanticRegex("value", "^[0-9]{4,5}$");
		}
		const auto match_case = anofox::text_types::MatchCase(
		    validators[i], veto, anofox::text_types::Denominator::ELIGIBLE);
		aggregates += ", coalesce(avg(" + match_case + "), 0)::DOUBLE AS " + rate;
		winner += " WHEN " + rate + " >= 0.8 THEN " + SemanticLiteral(names[i]);
		if (i) {
			keys += ", ";
			shares += ", ";
		}
		keys += SemanticLiteral(names[i]);
		shares += rate;
	}
	winner += " ELSE NULL::VARCHAR END";
	const string col = QuoteSqlIdentifier(column.name);
	// A secondary value key makes hash collisions deterministic. DISTINCT precedes LIMIT.
	string sql = "WITH __anofox_sample AS MATERIALIZED (SELECT __raw AS value FROM ("
	             "SELECT DISTINCT __raw FROM (SELECT CAST(" + col + " AS VARCHAR) COLLATE \"binary\" AS __raw FROM " +
	             BuildQueryTableRef(table_name) + " WHERE " + col + " IS NOT NULL) __anofox_binary "
	             "ORDER BY hash(__raw), __raw LIMIT " + std::to_string(sample_size) + ")), "
	             "__anofox_stats AS MATERIALIZED (SELECT count(*)::BIGINT AS sampled_count, "
	             "coalesce(list(value ORDER BY hash(value), value)[1:3], []::VARCHAR[]) AS examples, "
	             "list_concat(CASE WHEN bool_or(" + SemanticRegex("value", PROFILE_NUMERIC_PATTERN) +
	             ") THEN ['numeric_string'] ELSE []::VARCHAR[] END, CASE WHEN bool_or(" +
	             SemanticRegex("value", PROFILE_DATE_PATTERN) +
	             ") THEN ['iso_date'] ELSE []::VARCHAR[] END) AS patterns" + aggregates +
	             " FROM __anofox_sample), "
	             "__anofox_validated AS MATERIALIZED (SELECT *, " + winner + " AS validator, "
	             "map([" + keys + "], [" + shares + "]) AS validator_shares FROM __anofox_stats) ";
	string semantic_type = "validator", confidence = "map_extract_value(validator_shares, validator)";
	string share = "coalesce(" + confidence + ", 0)::DOUBLE";
	string method = "CASE WHEN validator IS NOT NULL THEN 'validator' ELSE 'none' END";
	string source = "__anofox_validated";
	if (use_decide && column.type.id() == LogicalTypeId::VARCHAR) {
		// Defense in depth: the model id is mutable in decide. Re-check immediately
		// before inference and keep the result as an explicit CASE dependency, so
		// optimizer projection/filter movement cannot evaluate inference first.
		// This is not atomic with decide's lookup; a pinned/local-only API is still needed.
        string guard_join;
        auto guarded_call=GuardedSemanticChoiceSQL("value",labels,model,allow_remote,"profile_semantic_types");
		// Materialize before unnesting labels: one call per unresolved sampled value.
		sql += ", __anofox_distributions AS MATERIALIZED (SELECT value, " + guarded_call +
		       " AS distribution FROM __anofox_sample CROSS JOIN __anofox_validated" + guard_join +
		       " WHERE validator IS NULL), "
		       "__anofox_answers AS MATERIALIZED (SELECT * FROM __anofox_distributions WHERE distribution IS NOT NULL), "
		       "__anofox_votes AS (SELECT value, label, ord, row_number() OVER (PARTITION BY value "
		       "ORDER BY map_extract_value(distribution, label) DESC NULLS LAST, ord) AS rank "
		       "FROM __anofox_answers CROSS JOIN unnest(" + labels + ") WITH ORDINALITY AS options(label, ord)), "
		       "__anofox_majority AS (SELECT label, count(*)::DOUBLE / (SELECT count(*) FROM __anofox_answers) AS __vote_share "
		       "FROM __anofox_votes WHERE rank = 1 GROUP BY label ORDER BY count(*) DESC, min(ord) LIMIT 1), "
		       "__anofox_decided AS (SELECT label, __vote_share, (SELECT avg(map_extract_value(distribution, label)) "
		       "FROM __anofox_answers) AS confidence FROM __anofox_majority) ";
		semantic_type = "coalesce(validator, label)";
		confidence = "CASE WHEN validator IS NOT NULL THEN " + confidence + " ELSE confidence END";
		share = "CASE WHEN validator IS NOT NULL THEN map_extract_value(validator_shares, validator) "
		        "ELSE coalesce(__vote_share, 0) END::DOUBLE";
		method = "CASE WHEN validator IS NOT NULL THEN 'validator' WHEN label IS NOT NULL THEN 'decide' ELSE 'none' END";
		source += " LEFT JOIN __anofox_decided ON true";
	}
	sql += "SELECT " + std::to_string(ordinal) + " AS __ord, " + SemanticLiteral(column.name) + " AS column_name, " + semantic_type +
	       " AS semantic_type, " + confidence + "::DOUBLE AS confidence, " + share +
	       " AS \"share\", sampled_count, " + method + " AS \"method\", "
	       "struct_pack(examples := examples, patterns := patterns, validator_shares := validator_shares) AS evidence FROM " + source;
	return sql;
}

static unique_ptr<TableRef> ProfileSemanticBindReplace(ClientContext &context, TableFunctionBindInput &input) {
	const string function_name = "profile_semantic_types";
	PostHogTelemetry::Instance().RecordFunctionCall(function_name);
	const auto table_name = RequireNameArgument(input, 0, function_name, "table_name");
	auto param = [&](const char *name) {
		auto value = duckdb_compat::FindNamedParameter(input.named_parameters, name);
		return value ? *value : Value();
	};
	const auto size = param("sample_size");
	const int64_t sample_size = size.IsNull() ? 200 : size.GetValue<int64_t>();
	if (sample_size <= 0) {
		throw BinderException("profile_semantic_types: sample_size must be positive");
	}
	const auto decide = param("use_decide"), remote = param("allow_remote");
	const bool use_decide = decide.IsNull() || decide.GetValue<bool>();
	const bool allow_remote = !remote.IsNull() && remote.GetValue<bool>();
	vector<string> requested;
	const auto columns = param("columns");
	if (!columns.IsNull()) {
		if (ListValue::GetChildren(columns).empty()) {
			throw BinderException("profile_semantic_types: columns must not be empty");
		}
		for (const auto &column : ListValue::GetChildren(columns)) {
			requested.push_back(RequireNonNullArgument(&column, function_name, "column"));
		}
	}
	const auto resolved = RequireRelationColumns(context, function_name, table_name, requested, columns.IsNull());
	vector<string> resolved_names;
	for (const auto &column : resolved) {
		resolved_names.push_back(column.name);
	}
	RejectDuplicateColumns(function_name, resolved_names);
	Value label_values = param("labels");
	if (label_values.IsNull()) {
		vector<Value> defaults;
		for (const auto label : {"person_name", "company_name", "street_address", "postal_code", "city", "country",
		                         "product_description", "material_number", "free_text_note", "other"}) {
			defaults.emplace_back(label);
		}
		label_values = Value::LIST(LogicalTypeId::VARCHAR, std::move(defaults));
	}
	if (ListValue::GetChildren(label_values).empty()) {
		throw BinderException("profile_semantic_types: labels must not be empty");
	}
	vector<string> seen_labels;
	for (const auto &label : ListValue::GetChildren(label_values)) {
		if (label.IsNull() || label.ToString().find_first_not_of(" \t\n\r") == string::npos) {
			throw BinderException("profile_semantic_types: labels must not contain NULL or blank entries");
		}
		const auto text = label.ToString();
		if (std::find(seen_labels.begin(), seen_labels.end(), text) != seen_labels.end()) {
			throw BinderException("profile_semantic_types: labels must not contain duplicates ('" + text + "')");
		}
		seen_labels.push_back(text);
	}
	const string labels = BuildVarcharArrayLiteral(label_values);
	const bool needs_decide = use_decide && std::any_of(resolved.begin(), resolved.end(), [](const ResolvedColumn &column) {
		return column.type.id() == LogicalTypeId::VARCHAR;
	});
	const string model = needs_decide ? ResolveSemanticModel(context, param("model"), allow_remote) : "";
	Value region;
	context.TryGetCurrentSetting("anofox_tab_phonenumber_default_region", region);
	string sql;
	idx_t ordinal = 0;
	for (const auto &column : resolved) {
		if (!sql.empty()) {
			sql += " UNION ALL ";
		}
		sql += "(" + SemanticColumnSQL(table_name, column, sample_size, labels, use_decide, allow_remote, model,
		                              region.IsNull() ? "US" : region.ToString(), ordinal++) + ")";
	}
	AnofoxTrace(AnofoxLogLevel::Debug, "profile_semantic_types: table='" + table_name + "', columns=" +
	            std::to_string(resolved.size()) + ", sample_size=" + std::to_string(sample_size) +
	            ", use_decide=" + (use_decide ? "true" : "false"));
	return ParseSubquery("SELECT * EXCLUDE (__ord) FROM (" + sql + ") __anofox_ordered ORDER BY __ord",
	                     context, "profile_semantic_types: failed to parse generated query");
}

} // anonymous namespace

//===--------------------------------------------------------------------===//
// Registration
//===--------------------------------------------------------------------===//

string ResolveSemanticModelForCaller(ClientContext &context,const Value &requested,bool allow_remote,const string &caller) {
 return ResolveSemanticModel(context,requested,allow_remote,caller);
}
string GuardedSemanticChoiceSQL(const string &value,const string &labels,const string &model,bool allow_remote,const string &caller) {
 auto literal=[](const string &text){return "'"+EscapeSqlStringLiteral(text)+"'";};
 auto call="decide_choice_distribution("+value+",'What kind of data value is this?',"+labels+","+literal(model)+")";
 if(allow_remote) return call;
 auto error=literal(caller+": decide model is missing or remote; explicitly allow_remote for hosted inference");
 return "CASE WHEN (SELECT CASE WHEN count(*)=1 AND bool_and(coalesce(provider IN ('local','stub') AND mode<>'remote',false)) THEN true ELSE error("+error+") END FROM decide_models() WHERE model="+literal(model)+") THEN "+call+" ELSE NULL END";
}

void RegisterProfileFunctions(ExtensionLoader &loader) {
	TableFunction semantic("anofox_tab_profile_semantic_types", {LogicalTypeId::VARCHAR}, nullptr, nullptr);
	semantic.bind_replace = DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, ProfileSemanticBindReplace);
	duckdb_compat::AddNamedParameter(semantic, "columns", LogicalType::LIST(LogicalTypeId::VARCHAR));
	duckdb_compat::AddNamedParameter(semantic, "labels", LogicalType::LIST(LogicalTypeId::VARCHAR));
	duckdb_compat::AddNamedParameter(semantic, "sample_size", LogicalTypeId::BIGINT);
	duckdb_compat::AddNamedParameter(semantic, "use_decide", LogicalTypeId::BOOLEAN);
	duckdb_compat::AddNamedParameter(semantic, "allow_remote", LogicalTypeId::BOOLEAN);
	duckdb_compat::AddNamedParameter(semantic, "model", LogicalTypeId::VARCHAR);
	{
		FunctionDescription desc;
		desc.description = "Profiles semantic types using deterministic distinct samples, validators and optional local-by-default decide classification. Requires anofox_decide unless use_decide := false.";
		desc.parameter_names = {"table_name"};
		desc.parameter_types = {LogicalTypeId::VARCHAR};
		desc.examples = {"SELECT * FROM profile_semantic_types('orders', use_decide := false);"};
		desc.categories = {"profiling", "data-quality"};
		RegisterTableFunctionWithAlias(loader, semantic, "profile_semantic_types", {std::move(desc)});
	}

	// profile_summary(table_name VARCHAR) → bind_replace, pure SQL
	TableFunction summary_func("anofox_tab_profile_summary", {LogicalType(LogicalTypeId::VARCHAR)}, nullptr,
	                           nullptr);
	summary_func.bind_replace = DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, ProfileSummaryBindReplace);
	{
		FunctionDescription desc;
		desc.description = "Returns a summary profile of all columns in a table, including min, max, null_count, and distinct_count.";
		desc.parameter_names = {"table_name"};
		desc.parameter_types = {LogicalType::VARCHAR};
		desc.examples = {"SELECT * FROM profile_summary('orders');"};
		desc.categories = {"profiling", "data-quality"};
		RegisterTableFunctionWithAlias(loader, summary_func, "profile_summary", {std::move(desc)});
	}

	// profile_table(table_name [, cols [, sample_size [, exact]]]) — multiple overloads
	TableFunctionSet profile_set("anofox_tab_profile_table");

	TableFunction p1("anofox_tab_profile_table", {LogicalType(LogicalTypeId::VARCHAR)}, DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, ProfileTableExecute),
	                 DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, ProfileTableBind), ProfileTableInit);
	profile_set.AddFunction(p1);

	TableFunction p2("anofox_tab_profile_table",
	                 {LogicalType(LogicalTypeId::VARCHAR), LogicalType::LIST(LogicalType(LogicalTypeId::VARCHAR))},
	                 DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, ProfileTableExecute), DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, ProfileTableBind), ProfileTableInit);
	profile_set.AddFunction(p2);

	TableFunction p3("anofox_tab_profile_table",
	                 {LogicalType(LogicalTypeId::VARCHAR), LogicalType::LIST(LogicalType(LogicalTypeId::VARCHAR)),
	                  LogicalType(LogicalTypeId::BIGINT)},
	                 DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, ProfileTableExecute), DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, ProfileTableBind), ProfileTableInit);
	profile_set.AddFunction(p3);

	TableFunction p4("anofox_tab_profile_table",
	                 {LogicalType(LogicalTypeId::VARCHAR), LogicalType::LIST(LogicalType(LogicalTypeId::VARCHAR)),
	                  LogicalType(LogicalTypeId::BIGINT), LogicalType(LogicalTypeId::BOOLEAN)},
	                 DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, ProfileTableExecute), DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, ProfileTableBind), ProfileTableInit);
	profile_set.AddFunction(p4);

	{
		FunctionDescription desc;
		desc.description = "Profiles selected columns of a table with detailed statistics (min, max, mean, stddev, null_count, distinct_count, sample rows). Optionally filters columns, sets sample size, or uses exact counts.";
		desc.parameter_names = {"table_name", "columns", "sample_size", "exact"};
		desc.examples = {"SELECT * FROM profile_table('orders');", "SELECT * FROM profile_table('orders', ['amount', 'status']);"};
		desc.categories = {"profiling", "data-quality"};
		RegisterTableFunctionSetWithAlias(loader, profile_set, "profile_table", {std::move(desc)});
	}

	// profile_correlations(table_name [, cols]) — two overloads
	TableFunctionSet corr_set("anofox_tab_profile_correlations");

	TableFunction c1("anofox_tab_profile_correlations", {LogicalType(LogicalTypeId::VARCHAR)},
	                 DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, ProfileCorrelationsExecute), DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, ProfileCorrelationsBind),
	                 ProfileCorrelationsInit);
	corr_set.AddFunction(c1);

	TableFunction c2("anofox_tab_profile_correlations",
	                 {LogicalType(LogicalTypeId::VARCHAR), LogicalType::LIST(LogicalType(LogicalTypeId::VARCHAR))},
	                 DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, ProfileCorrelationsExecute), DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, ProfileCorrelationsBind),
	                 ProfileCorrelationsInit);
	corr_set.AddFunction(c2);

	{
		FunctionDescription desc;
		desc.description = "Computes pairwise Pearson correlation coefficients for numeric columns in a table.";
		desc.parameter_names = {"table_name", "columns"};
		desc.examples = {"SELECT * FROM profile_correlations('orders');", "SELECT * FROM profile_correlations('orders', ['amount', 'qty']);"};
		desc.categories = {"profiling", "statistics"};
		RegisterTableFunctionSetWithAlias(loader, corr_set, "profile_correlations", {std::move(desc)});
	}
}

} // namespace anofox
} // namespace duckdb
