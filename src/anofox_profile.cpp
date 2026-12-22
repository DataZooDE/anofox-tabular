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
// Arguments and columns
//===--------------------------------------------------------------------===//

// The optional `columns` list (second argument) of profile_table and profile_correlations. NULL
// entries are skipped; an empty result means all columns.
static vector<string> ReadColumnFilter(const TableFunctionBindInput &input) {
	vector<string> filter;
	if (input.inputs.size() > 1 && !input.inputs[1].IsNull() &&
	    input.inputs[1].type().id() == LogicalTypeId::LIST) {
		for (const auto &child : ListValue::GetChildren(input.inputs[1])) {
			if (!child.IsNull()) {
				filter.push_back(child.ToString());
			}
		}
	}
	return filter;
}

// The columns of `table_name` in table order, bound in the caller's context (TEMP tables and
// uncommitted changes included; no rows are read). A non-empty `filter` restricts them to the
// named columns, each once; names match case-insensitively like DuckDB identifiers, and an
// unknown name is an error naming `function_name` instead of a silent miss.
static vector<ResolvedColumn> ResolveProfileColumns(ClientContext &context, const string &function_name,
                                                    const string &table_name, const vector<string> &filter) {
	auto available = RequireRelationColumns(context, function_name, table_name, {}, /*all_when_empty=*/true);
	if (filter.empty()) {
		return available;
	}
	vector<string> available_names;
	for (const auto &column : available) {
		available_names.push_back(column.name);
	}
	vector<bool> selected(available.size(), false);
	for (auto idx : MatchColumnNames(function_name, table_name, available_names, filter)) {
		selected[idx] = true;
	}
	vector<ResolvedColumn> result;
	for (idx_t i = 0; i < available.size(); i++) {
		if (selected[i]) {
			result.push_back(available[i]);
		}
	}
	return result;
}

//===--------------------------------------------------------------------===//
// profile_summary — bind_replace, pure SQL
//===--------------------------------------------------------------------===//

// The number of columns per type bucket. Every column lands in exactly one bucket, so the buckets
// add up to `total`: types outside the named buckets (UUID, BIT, ENUM, JSON, ...) count as other.
struct ColumnTypeCounts {
	idx_t total = 0;
	idx_t numeric = 0;
	idx_t text = 0;
	idx_t temporal = 0;
	idx_t boolean = 0;
	idx_t complex = 0;
	idx_t other = 0;
};

static ColumnTypeCounts CountColumnTypes(const vector<ResolvedColumn> &columns) {
	ColumnTypeCounts counts;
	for (const auto &column : columns) {
		const auto category = ClassifyColumn(column.type.ToString());
		counts.total++;
		if (category == ColumnCategory::NUMERIC) {
			counts.numeric++;
		} else if (category == ColumnCategory::STRING) {
			counts.text++;
		} else if (category == ColumnCategory::TEMPORAL) {
			counts.temporal++;
		} else if (category == ColumnCategory::BOOLEAN) {
			counts.boolean++;
		} else if (IsComplexCategory(category)) {
			counts.complex++;
		} else {
			counts.other++;
		}
	}
	return counts;
}

// One scan yields the row, duplicate and NULL counts: the rows are grouped by all columns, and a
// group of n equal rows holds n - 1 duplicates and n NULLs for each of its NULL columns. The
// grouped columns are renamed (__c_<i>), so no column name can collide with the count.
static string BuildProfileSummarySQL(const string &table_name, const vector<ResolvedColumn> &columns) {
	string group_columns;
	string null_counts;
	for (idx_t i = 0; i < columns.size(); i++) {
		const auto alias = "__c_" + std::to_string(i);
		group_columns += ", " + EscapeIdentifier(columns[i].name) + " AS " + alias;
		null_counts += i > 0 ? ", " : "";
		null_counts += "COALESCE(SUM(CASE WHEN " + alias + " IS NULL THEN __anofox_cnt ELSE 0 END), 0)";
	}
	// The sum of a list instead of a chain of additions, which would exceed max_expression_depth on
	// a table with 1000 columns
	const string total_nulls = columns.empty() ? "0" : "list_sum([" + null_counts + "])";
	const auto counts = CountColumnTypes(columns);
	const auto column_count = std::to_string(counts.total);
	auto count_column = [](idx_t count, const string &name) {
		return " " + std::to_string(count) + "::BIGINT AS " + name + ",";
	};
	// estimated_memory_bytes: rough approximation as row_count * column_count * 8.
	// Assumes an average of 8 bytes per cell across all column types.
	return "WITH __anofox_grouped AS (SELECT COUNT(*) AS __anofox_cnt" + group_columns + " FROM " +
	       BuildQueryTableRef(table_name) + (columns.empty() ? "" : " GROUP BY ALL") +
	       "), __anofox_agg AS (SELECT"
	       " CAST(COALESCE(SUM(__anofox_cnt), 0) AS BIGINT) AS row_count,"
	       " CAST(COALESCE(SUM(__anofox_cnt - 1), 0) AS BIGINT) AS duplicate_row_count,"
	       " CAST(" + total_nulls + " AS BIGINT) AS total_nulls"
	       " FROM __anofox_grouped)"
	       " SELECT row_count," +
	       count_column(counts.total, "column_count") + count_column(counts.numeric, "numeric_columns") +
	       count_column(counts.text, "string_columns") + count_column(counts.temporal, "temporal_columns") +
	       count_column(counts.boolean, "boolean_columns") + count_column(counts.complex, "complex_columns") +
	       count_column(counts.other, "other_columns") +
	       " total_nulls,"
	       " CASE WHEN row_count = 0 OR " + column_count + " = 0 THEN 0.0"
	       " ELSE CAST(total_nulls AS DOUBLE) / (CAST(row_count AS DOUBLE) * CAST(" + column_count +
	       " AS DOUBLE)) END AS total_null_rate,"
	       " duplicate_row_count,"
	       " CAST(row_count * " + column_count + " * 8 AS BIGINT) AS estimated_memory_bytes"
	       " FROM __anofox_agg";
}

static unique_ptr<TableRef> ProfileSummaryBindReplace(ClientContext &context, TableFunctionBindInput &input) {
	MarkStatementAlwaysRebind(input);
	PostHogTelemetry::Instance().RecordFunctionCall("profile_summary");
	if (input.inputs.empty()) {
		throw BinderException("profile_summary requires 1 argument: table_name");
	}
	const auto table_name = RequireNonNullArgument(input, 0, "profile_summary", "table_name");
	const auto columns = ResolveProfileColumns(context, "profile_summary", table_name, {});
	AnofoxTrace(AnofoxLogLevel::Debug,
	            "profile_summary: table='" + table_name + "', columns=" + std::to_string(columns.size()));
	return ParseSubquery(BuildProfileSummarySQL(table_name, columns), context,
	                     "Failed to parse profile_summary query");
}

//===--------------------------------------------------------------------===//
// profile_table — bind_replace, pure SQL
//===--------------------------------------------------------------------===//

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

// The profile of one column of __anofox_src: a row with the position `ordinal` as __ord, followed
// by the 29 result columns. `is_sampled_sql` and `actual_sample_size_sql` are the expressions of
// the result columns of those names.
static string BuildColumnProfileSQL(const string &col_name, const string &col_type, idx_t ordinal,
                                    const string &is_sampled_sql, const string &actual_sample_size_sql) {
	const auto cat = ClassifyColumn(col_type);
	string ec = EscapeIdentifier(col_name);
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
	// ASC is explicit in every ORDER BY of the generated SQL: it runs in the caller's session, whose
	// default_order setting would otherwise turn p25 into p75
	string p25_sql     = num_dbl("PERCENTILE_CONT(0.25) WITHIN GROUP (ORDER BY " + finite + " ASC)");
	string p75_sql     = num_dbl("PERCENTILE_CONT(0.75) WITHIN GROUP (ORDER BY " + finite + " ASC)");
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
		p25_sql = "CAST(PERCENTILE_CONT(0.25) WITHIN GROUP (ORDER BY " + ec + " ASC) AS DOUBLE)";
		p75_sql = "CAST(PERCENTILE_CONT(0.75) WITHIN GROUP (ORDER BY " + ec + " ASC) AS DOUBLE)";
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
	    "(SELECT LIST({'value': " + display_sql("v") + ", 'count': CAST(cnt AS BIGINT)} ORDER BY cnt DESC, v ASC)"
	    " FROM (SELECT " + ec + " AS v, COUNT(*) AS cnt FROM __anofox_src"
	    "       WHERE " + top_val_filter +
	    "       GROUP BY " + ec +
	    "       ORDER BY cnt DESC, v ASC LIMIT 5))";

	return "SELECT"
	       " " + std::to_string(ordinal) + "::BIGINT AS __ord,"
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
	       " CAST(" + is_sampled_sql + " AS BOOLEAN) AS is_sampled,"
	       " CAST(" + actual_sample_size_sql + " AS BIGINT) AS actual_sample_size,"
	       " " + nan_sql + " AS nan_count,"
	       " " + inf_sql + " AS inf_count"
	       " FROM __anofox_src";
}

// The 29 result columns of profile_table without any row
static string BuildEmptyProfileSQL() {
	static const std::vector<std::pair<const char *, const char *>> RESULT_COLUMNS = {
	    {"column_name", "VARCHAR"},     {"column_type", "VARCHAR"},
	    {"row_count", "BIGINT"},        {"null_count", "BIGINT"},
	    {"null_rate", "DOUBLE"},        {"distinct_count", "BIGINT"},
	    {"distinct_rate", "DOUBLE"},    {"min_val", "VARCHAR"},
	    {"max_val", "VARCHAR"},         {"mean", "DOUBLE"},
	    {"median", "DOUBLE"},           {"stddev", "DOUBLE"},
	    {"p25", "DOUBLE"},              {"p75", "DOUBLE"},
	    {"skewness", "DOUBLE"},         {"kurtosis", "DOUBLE"},
	    {"top_values", "STRUCT(\"value\" VARCHAR, \"count\" BIGINT)[]"},
	    {"avg_length", "DOUBLE"},       {"min_length", "BIGINT"},
	    {"max_length", "BIGINT"},       {"pattern_summary", "VARCHAR"},
	    {"is_unique", "BOOLEAN"},       {"is_constant", "BOOLEAN"},
	    {"zero_count", "BIGINT"},       {"negative_count", "BIGINT"},
	    {"is_sampled", "BOOLEAN"},      {"actual_sample_size", "BIGINT"},
	    {"nan_count", "BIGINT"},        {"inf_count", "BIGINT"}};
	string sql;
	for (const auto &column : RESULT_COLUMNS) {
		sql += sql.empty() ? "SELECT" : ",";
		sql += string(" CAST(NULL AS ") + column.second + ") AS " + column.first;
	}
	return sql + " WHERE FALSE";
}

// DuckDB's limit for USING SAMPLE reservoir(n ROWS), SampleOptions::MAX_SAMPLE_ROWS: a larger n is
// a parser error
static constexpr int64_t MAX_RESERVOIR_ROWS = 1'000'000'000;

// The profile of `columns`, one row each, in the given order. Unless `exact`, a table of more than
// `sample_size` rows is reduced to a sample. The row count is only known when the query runs, so
// __anofox_src has a branch for the whole table and one for the sample, and the condition on the
// row count empties the one that does not apply.
static string BuildProfileTableSQL(const string &table_name, const vector<ResolvedColumn> &columns,
                                   int64_t sample_size, bool exact) {
	if (columns.empty()) {
		return BuildEmptyProfileSQL();
	}
	const auto table_ref = BuildQueryTableRef(table_name);
	// The profiled columns only: __anofox_src is materialized
	string select_columns = "SELECT ";
	for (idx_t i = 0; i < columns.size(); i++) {
		select_columns += (i > 0 ? ", " : "") + EscapeIdentifier(columns[i].name);
	}
	select_columns += " FROM " + table_ref;

	string sql;
	string is_sampled_sql;
	string actual_sample_size_sql;
	// The sample clause is part of the query for a small table too, so a sample_size above its limit
	// must not reach it: every row is read then, and the profile is reported as not sampled
	if (exact || sample_size > MAX_RESERVOIR_ROWS) {
		sql = "WITH __anofox_src AS MATERIALIZED (" + select_columns + ")";
		is_sampled_sql = "FALSE";
		actual_sample_size_sql = "COUNT(*)";
	} else {
		const auto limit = std::to_string(sample_size);
		// USING SAMPLE applies to the second SELECT only. REPEATABLE needs an explicit sampling
		// method; "USING SAMPLE n ROWS REPEATABLE (s)" is a syntax error
		sql = "WITH __anofox_meta AS MATERIALIZED (SELECT COUNT(*) AS __total_rows FROM " + table_ref +
		      "), __anofox_src AS MATERIALIZED (" + select_columns + " WHERE (SELECT __total_rows <= " + limit +
		      " FROM __anofox_meta) UNION ALL SELECT * FROM (" + select_columns + " WHERE (SELECT __total_rows > " +
		      limit + " FROM __anofox_meta)) USING SAMPLE reservoir(" + limit + " ROWS) REPEATABLE (42))";
		is_sampled_sql = "(SELECT __total_rows > " + limit + " FROM __anofox_meta)";
		actual_sample_size_sql = "(SELECT LEAST(__total_rows, " + limit + ") FROM __anofox_meta)";
	}

	string profiles;
	for (idx_t i = 0; i < columns.size(); i++) {
		profiles += i > 0 ? "\nUNION ALL\n" : "";
		profiles += BuildColumnProfileSQL(columns[i].name, columns[i].type.ToString(), i, is_sampled_sql,
		                                  actual_sample_size_sql);
	}
	// The branches run in parallel; __ord keeps the column order
	return sql + " SELECT * EXCLUDE (__ord) FROM (" + profiles + ") __anofox_ordered ORDER BY __ord ASC";
}

static unique_ptr<TableRef> ProfileTableBindReplace(ClientContext &context, TableFunctionBindInput &input) {
	MarkStatementAlwaysRebind(input);
	PostHogTelemetry::Instance().RecordFunctionCall("profile_table");
	if (input.inputs.empty()) {
		throw BinderException("profile_table requires at least 1 argument: table_name");
	}
	const auto table_name = RequireNonNullArgument(input, 0, "profile_table", "table_name");
	const auto filter = ReadColumnFilter(input);

	int64_t sample_size = 1'000'000;
	if (input.inputs.size() > 2 && !input.inputs[2].IsNull()) {
		sample_size = input.inputs[2].GetValue<int64_t>();
		if (sample_size <= 0) {
			throw BinderException("sample_size must be positive");
		}
	}
	const bool exact = input.inputs.size() > 3 && !input.inputs[3].IsNull() && input.inputs[3].GetValue<bool>();

	const auto columns = ResolveProfileColumns(context, "profile_table", table_name, filter);
	AnofoxTrace(AnofoxLogLevel::Debug,
	            "profile_table: table='" + table_name + "', columns=" + std::to_string(columns.size()) +
	                ", sample_size=" + std::to_string(sample_size) + ", exact=" + (exact ? "true" : "false"));
	return ParseSubquery(BuildProfileTableSQL(table_name, columns, sample_size, exact), context,
	                     "Failed to parse profile_table query");
}

//===--------------------------------------------------------------------===//
// profile_correlations — bind_replace, pure SQL
//===--------------------------------------------------------------------===//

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
	return "(CAST(RANK() OVER (ORDER BY " + expr + " ASC) AS DOUBLE) + (CAST(COUNT(*) OVER (ORDER BY " + expr +
	       " ASC RANGE BETWEEN CURRENT ROW AND CURRENT ROW) AS DOUBLE) - 1.0) / 2.0)";
}

// The query for all pairs (i, j), i < j, of the numeric columns `columns`, in that order.
// A column is clean when all of its values are finite (no NULL, NaN or Inf), which is only known
// when the query runs. A pair of two clean columns uses every row, so the ranks of a clean column
// are the same in all of its pairs: they are computed once, and one aggregation yields the
// coefficients of all clean pairs. The other pairs are ranked among the rows where both values are
// finite. Each pair has a branch for either case, and the conditions on __anofox_clean empty the
// one that does not apply before its rows are ranked.
static string BuildCorrelationsSQL(const string &table_name, const vector<ResolvedColumn> &columns) {
	// The values as DOUBLE: integer and DECIMAL columns as the exact difference to a reference value
	// (ExactCenteringType), so values above 2^53 stay distinct; Pearson's r does not change under
	// the shift
	vector<string> values;
	string source_columns, clean_flags, clean_flag_list, clean_columns, clean_ranks, clean_aggregates;
	for (idx_t i = 0; i < columns.size(); i++) {
		const auto a = std::to_string(i);
		const auto ec = EscapeIdentifier(columns[i].name);
		const auto centering_type = ExactCenteringType(columns[i].type.ToString());
		values.push_back(centering_type.empty()
		                     ? "TRY_CAST(" + ec + " AS DOUBLE)"
		                     : CenteredDoubleSQL(ec, centering_type,
		                                         "(SELECT " + CenteringReferenceSQL(ec, centering_type) +
		                                             " FROM __anofox_src)"));
		const string separator = i > 0 ? ", " : "";
		source_columns += separator + ec;
		clean_flags += separator + "COUNT(*) = COUNT(*) FILTER (WHERE " + IsFiniteSQL(ec) + ") AS __clean_" + a;
		clean_flag_list += separator + "CASE WHEN __clean_" + a + " THEN 1 ELSE 0 END";
		clean_columns += separator + "CASE WHEN __anofox_clean.__clean_" + a + " THEN __anofox_src." + ec +
		                 " END AS " + ec;
		clean_ranks += separator + values[i] + " AS __v_" + a + ", " + MidRankSQL(ec) + " AS __r_" + a;
		for (idx_t j = i + 1; j < columns.size(); j++) {
			const auto b = std::to_string(j);
			clean_aggregates += ", CORR(__v_" + a + ", __v_" + b + ") AS __p_" + a + "_" + b;
			clean_aggregates += ", CORR(__r_" + a + ", __r_" + b + ") AS __s_" + a + "_" + b;
		}
	}

	// __anofox_src is materialized: the reference values and every pair with a non-finite value read
	// it again. __anofox_clean_ranked replaces the columns that are not clean by NULL, so their NaN
	// and Inf values never reach CORR.
	string sql = "WITH __anofox_src AS MATERIALIZED (SELECT " + source_columns + " FROM " +
	             BuildQueryTableRef(table_name) + "), __anofox_clean AS MATERIALIZED (SELECT *, list_sum([" +
	             clean_flag_list + "]) AS __clean_count FROM (SELECT " + clean_flags +
	             " FROM __anofox_src) _clean_flags), __anofox_clean_ranked AS (SELECT " + clean_ranks +
	             " FROM (SELECT " + clean_columns +
	             " FROM __anofox_src, __anofox_clean WHERE __anofox_clean.__clean_count >= 2) _clean_src)"
	             ", __anofox_clean_agg AS MATERIALIZED (SELECT CAST(COUNT(*) AS BIGINT) AS __n" +
	             clean_aggregates + " FROM __anofox_clean_ranked)";

	string pairs;
	idx_t ordinal = 0;
	for (idx_t i = 0; i < columns.size(); i++) {
		for (idx_t j = i + 1; j < columns.size(); j++) {
			const auto a = std::to_string(i);
			const auto b = std::to_string(j);
			const auto ea = EscapeIdentifier(columns[i].name);
			const auto eb = EscapeIdentifier(columns[j].name);
			const auto both_clean = "(__clean_" + a + " AND __clean_" + b + ")";
			const auto pair_columns = "SELECT " + std::to_string(ordinal++) + "::BIGINT AS __ord, '" +
			                          EscapeStringLiteral(columns[i].name) + "' AS column_a, '" +
			                          EscapeStringLiteral(columns[j].name) + "' AS column_b, ";
			// The coefficients are clamped to [-1, 1]: floating-point rounding can yield
			// 1.0000000000000002
			pairs += pairs.empty() ? "" : "\nUNION ALL\n";
			pairs += pair_columns + ClampUnitSQL("__p_" + a + "_" + b) + " AS pearson, " +
			         ClampUnitSQL("__s_" + a + "_" + b) +
			         " AS spearman, __n AS n FROM __anofox_clean_agg, __anofox_clean WHERE " + both_clean;
			pairs += "\nUNION ALL\n" + pair_columns + ClampUnitSQL("__p") + " AS pearson, " + ClampUnitSQL("__s") +
			         " AS spearman, __n AS n FROM ("
			         "SELECT CORR(__v_a, __v_b) AS __p, CORR(__r_a, __r_b) AS __s, CAST(COUNT(*) AS BIGINT) AS __n"
			         " FROM (SELECT " + values[i] + " AS __v_a, " + values[j] + " AS __v_b, " + MidRankSQL(ea) +
			         " AS __r_a, " + MidRankSQL(eb) + " AS __r_b FROM __anofox_src"
			         " WHERE (SELECT NOT " + both_clean + " FROM __anofox_clean)"
			         // finite pairs only: one NaN/Inf turns CORR into NaN
			         " AND " + IsFiniteSQL(ea) + " AND " + IsFiniteSQL(eb) +
			         ") _corr_sub) _corr_pair, __anofox_clean WHERE NOT " + both_clean;
		}
	}
	return sql + " SELECT column_a, column_b, pearson, spearman, n FROM (" + pairs +
	       ") __anofox_ordered ORDER BY __ord ASC";
}

static unique_ptr<TableRef> ProfileCorrelationsBindReplace(ClientContext &context, TableFunctionBindInput &input) {
	MarkStatementAlwaysRebind(input);
	PostHogTelemetry::Instance().RecordFunctionCall("profile_correlations");
	if (input.inputs.empty()) {
		throw BinderException("profile_correlations requires at least 1 argument: table_name");
	}
	const auto table_name = RequireNonNullArgument(input, 0, "profile_correlations", "table_name");
	const auto columns = ResolveProfileColumns(context, "profile_correlations", table_name, ReadColumnFilter(input));
	vector<ResolvedColumn> numeric_columns;
	for (const auto &column : columns) {
		if (ClassifyColumn(column.type.ToString()) == ColumnCategory::NUMERIC) {
			numeric_columns.push_back(column);
		}
	}
	AnofoxTrace(AnofoxLogLevel::Debug, "profile_correlations: table='" + table_name + "', " +
	                                       std::to_string(numeric_columns.size()) + " of " +
	                                       std::to_string(columns.size()) + " columns are numeric");
	const string sql = numeric_columns.size() < 2
	                       ? "SELECT NULL::VARCHAR AS column_a, NULL::VARCHAR AS column_b, NULL::DOUBLE AS pearson, "
	                         "NULL::DOUBLE AS spearman, NULL::BIGINT AS n WHERE FALSE"
	                       : BuildCorrelationsSQL(table_name, numeric_columns);
	return ParseSubquery(sql, context, "Failed to parse profile_correlations query");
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
	             "ORDER BY hash(__raw) ASC, __raw ASC LIMIT " + std::to_string(sample_size) + ")), "
	             "__anofox_stats AS MATERIALIZED (SELECT count(*)::BIGINT AS sampled_count, "
	             "coalesce(list(value ORDER BY hash(value) ASC, value ASC)[1:3], []::VARCHAR[]) AS examples, "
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
		       "ORDER BY map_extract_value(distribution, label) DESC NULLS LAST, ord ASC) AS rank "
		       "FROM __anofox_answers CROSS JOIN unnest(" + labels + ") WITH ORDINALITY AS options(label, ord)), "
		       "__anofox_majority AS (SELECT label, count(*)::DOUBLE / (SELECT count(*) FROM __anofox_answers) AS __vote_share "
		       "FROM __anofox_votes WHERE rank = 1 GROUP BY label ORDER BY count(*) DESC, min(ord) ASC LIMIT 1), "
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
	MarkStatementAlwaysRebind(input);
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
	// decide_model is an alias of model
	const auto model_param = param("model"), decide_model_param = param("decide_model");
	if (!model_param.IsNull() && !decide_model_param.IsNull() &&
	    model_param.ToString() != decide_model_param.ToString()) {
		throw BinderException(
		    "profile_semantic_types: cannot specify both 'model' and 'decide_model' with different values");
	}
	const auto effective_model = !model_param.IsNull() ? model_param : decide_model_param;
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
	if (!use_decide && (!effective_model.IsNull() || !remote.IsNull())) {
		throw BinderException("profile_semantic_types: unused decide options; model/decide_model/allow_remote require "
		                      "use_decide := true");
	}
	const string labels = BuildVarcharArrayLiteral(label_values);
	const bool needs_decide = use_decide && std::any_of(resolved.begin(), resolved.end(), [](const ResolvedColumn &column) {
		return column.type.id() == LogicalTypeId::VARCHAR;
	});
	const string model = needs_decide ? ResolveSemanticModel(context, effective_model, allow_remote) : "";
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
	return ParseSubquery("SELECT * EXCLUDE (__ord) FROM (" + sql + ") __anofox_ordered ORDER BY __ord ASC",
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
	duckdb_compat::AddNamedParameter(semantic, "decide_model", LogicalTypeId::VARCHAR);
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

	// profile_table(table_name [, cols [, sample_size [, exact]]]) — four overloads, bind_replace
	TableFunctionSet profile_set("anofox_tab_profile_table");

	TableFunction p1("anofox_tab_profile_table", {LogicalType(LogicalTypeId::VARCHAR)}, nullptr, nullptr);
	p1.bind_replace = DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, ProfileTableBindReplace);
	profile_set.AddFunction(p1);

	TableFunction p2("anofox_tab_profile_table",
	                 {LogicalType(LogicalTypeId::VARCHAR), LogicalType::LIST(LogicalType(LogicalTypeId::VARCHAR))},
	                 nullptr, nullptr);
	p2.bind_replace = DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, ProfileTableBindReplace);
	profile_set.AddFunction(p2);

	TableFunction p3("anofox_tab_profile_table",
	                 {LogicalType(LogicalTypeId::VARCHAR), LogicalType::LIST(LogicalType(LogicalTypeId::VARCHAR)),
	                  LogicalType(LogicalTypeId::BIGINT)},
	                 nullptr, nullptr);
	p3.bind_replace = DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, ProfileTableBindReplace);
	profile_set.AddFunction(p3);

	TableFunction p4("anofox_tab_profile_table",
	                 {LogicalType(LogicalTypeId::VARCHAR), LogicalType::LIST(LogicalType(LogicalTypeId::VARCHAR)),
	                  LogicalType(LogicalTypeId::BIGINT), LogicalType(LogicalTypeId::BOOLEAN)},
	                 nullptr, nullptr);
	p4.bind_replace = DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, ProfileTableBindReplace);
	profile_set.AddFunction(p4);

	{
		FunctionDescription desc;
		desc.description = "Profiles selected columns of a table with detailed statistics (min, max, mean, stddev, null_count, distinct_count, sample rows). Optionally filters columns, sets sample size, or uses exact counts.";
		desc.parameter_names = {"table_name", "columns", "sample_size", "exact"};
		desc.examples = {"SELECT * FROM profile_table('orders');", "SELECT * FROM profile_table('orders', ['amount', 'status']);"};
		desc.categories = {"profiling", "data-quality"};
		RegisterTableFunctionSetWithAlias(loader, profile_set, "profile_table", {std::move(desc)});
	}

	// profile_correlations(table_name [, cols]) — two overloads, bind_replace
	TableFunctionSet corr_set("anofox_tab_profile_correlations");

	TableFunction c1("anofox_tab_profile_correlations", {LogicalType(LogicalTypeId::VARCHAR)}, nullptr, nullptr);
	c1.bind_replace = DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, ProfileCorrelationsBindReplace);
	corr_set.AddFunction(c1);

	TableFunction c2("anofox_tab_profile_correlations",
	                 {LogicalType(LogicalTypeId::VARCHAR), LogicalType::LIST(LogicalType(LogicalTypeId::VARCHAR))},
	                 nullptr, nullptr);
	c2.bind_replace = DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, ProfileCorrelationsBindReplace);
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
