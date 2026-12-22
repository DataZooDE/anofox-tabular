#include "anofox_metric.hpp"
#include "anofox_check.hpp"
#include "anofox_isolation_forest.hpp"
#include "anofox_dbscan.hpp"
#include "anofox_function_alias.hpp"
#include "anofox_id_column.hpp"
#include "anofox_sql_utils.hpp"
#include "anofox_trace.hpp"
#include "telemetry.hpp"
#include "duckdb/function/table_function.hpp"
#include "duckdb/parser/parser.hpp"
#include "duckdb/parser/tableref/subqueryref.hpp"
#include "duckdb/common/exception.hpp"
#include "duckdb/common/string_util.hpp"
#include "duckdb/common/types/vector.hpp"
#include "duckdb/common/vector_operations/vector_operations.hpp"
#include "duckdb/catalog/catalog.hpp"
#include "duckdb/catalog/catalog_entry.hpp"
#include "duckdb/execution/execution_context.hpp"
#include "duckdb/main/client_context.hpp"
#include "duckdb/parallel/task_scheduler.hpp"
#include "duckdb_compat.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <mutex>
#include <sstream>
#include "anofox_tabular_banner.hpp"

namespace duckdb {
namespace anofox {

namespace {

// ParseSubquery, ValidateFiniteDouble and ParseCommaSeparatedColumns are shared
// helpers from anofox_sql_utils.hpp.

// Helper: Generate SQL for volume metrics
static string GenerateVolumeSQL(const string &table_ref, const Value &min_rows, const Value &max_rows) {
	string min_val = BigintThresholdSQL(min_rows);
	string max_val = BigintThresholdSQL(max_rows);

	return "SELECT "
		"CASE "
		"  WHEN (" + min_val + " IS NOT NULL AND row_count < " + min_val + ") OR "
		"       (" + max_val + " IS NOT NULL AND row_count > " + max_val + ") THEN 'fail' "
		"  ELSE 'pass' "
		"END AS status, "
		"row_count, "
		+ min_val + " AS min_threshold, "
		+ max_val + " AS max_threshold, "
		"CASE "
		"  WHEN (" + min_val + " IS NOT NULL AND row_count < " + min_val + ") THEN "
		"    'Row count ' || CAST(row_count AS VARCHAR) || ' is below minimum ' || CAST(" + min_val + " AS VARCHAR) "
		"  WHEN (" + max_val + " IS NOT NULL AND row_count > " + max_val + ") THEN "
		"    'Row count ' || CAST(row_count AS VARCHAR) || ' exceeds maximum ' || CAST(" + max_val + " AS VARCHAR) "
		"  ELSE 'Row count ' || CAST(row_count AS VARCHAR) || ' is within acceptable range' "
		"END AS message "
		"FROM (SELECT COUNT(*) AS row_count FROM (SELECT * FROM " + table_ref + "))";
}

// Helper: Generate SQL for null rate metrics.
// Empty-input semantics: an empty table yields null_count = 0, total_count = 0, null_rate = 0.0
// and passes trivially with an explicit message (instead of NULL rate and message).
static string GenerateNullRateSQL(const string &table_ref, const string &column_name, const Value &max_null_rate) {
	string max_rate_val = DoubleThresholdSQL(max_null_rate, "1.0");
	string col_id = QuoteSqlIdentifier(column_name);

	return "SELECT "
		"CASE WHEN null_rate <= " + max_rate_val + " THEN 'pass' ELSE 'fail' END AS status, "
		"null_count, "
		"total_count, "
		"null_rate, "
		+ max_rate_val + " AS threshold, "
		"CASE "
		"  WHEN total_count = 0 THEN 'Table is empty (0 rows); null rate check passed trivially' "
		"  WHEN null_rate <= " + max_rate_val + " THEN "
		"    'Null rate ' || " + RoundedNumberSQL("null_rate") + " || ' (' || CAST(null_count AS VARCHAR) || '/' || "
		"    CAST(total_count AS VARCHAR) || ') is acceptable' "
		"  ELSE "
		"    'Null rate ' || " + RoundedNumberSQL("null_rate") + " || ' (' || CAST(null_count AS VARCHAR) || '/' || "
		"    CAST(total_count AS VARCHAR) || ') exceeds maximum ' || CAST(" + max_rate_val + " AS VARCHAR) "
		"END AS message "
		"FROM (SELECT "
		"  COALESCE(CAST(SUM(CASE WHEN " + col_id + " IS NULL THEN 1 ELSE 0 END) AS BIGINT), 0) AS null_count, "
		"  COUNT(*) AS total_count, "
		"  COALESCE(CAST(SUM(CASE WHEN " + col_id + " IS NULL THEN 1 ELSE 0 END) AS DOUBLE) / NULLIF(COUNT(*), 0), 0.0) AS null_rate "
		"FROM " + table_ref + ")";
}

// Helper: Generate SQL for distinct count metrics
static string GenerateDistinctCountSQL(const string &table_ref, const string &column_name, const Value &min_distinct, const Value &max_distinct) {
	string min_val = BigintThresholdSQL(min_distinct);
	string max_val = BigintThresholdSQL(max_distinct);
	string col_id = QuoteSqlIdentifier(column_name);

	return "SELECT "
		"CASE "
		"  WHEN (" + min_val + " IS NOT NULL AND distinct_count < " + min_val + ") OR "
		"       (" + max_val + " IS NOT NULL AND distinct_count > " + max_val + ") THEN 'fail' "
		"  ELSE 'pass' "
		"END AS status, "
		"distinct_count, "
		+ min_val + " AS min_threshold, "
		+ max_val + " AS max_threshold, "
		"CASE "
		"  WHEN " + min_val + " IS NOT NULL AND distinct_count < " + min_val + " THEN "
		"    'Distinct count ' || CAST(distinct_count AS VARCHAR) || ' is below minimum ' || CAST(" + min_val + " AS VARCHAR) "
		"  WHEN " + max_val + " IS NOT NULL AND distinct_count > " + max_val + " THEN "
		"    'Distinct count ' || CAST(distinct_count AS VARCHAR) || ' exceeds maximum ' || CAST(" + max_val + " AS VARCHAR) "
		"  ELSE 'Distinct count ' || CAST(distinct_count AS VARCHAR) || ' is within acceptable range' "
		"END AS message "
		"FROM (SELECT COUNT(DISTINCT " + col_id + ") AS distinct_count FROM " + table_ref + ")";
}

// The CTEs that read the non-NULL values of `col_id` as DOUBLE: `__anofox_all_vals(val)` and, when the
// column has an exact numeric type (integers, DECIMAL), a one-row `__anofox_ref(r)` with the reference
// value the values are centred on (see ExactCenteringType): val is then the exact difference to
// it, so values above 2^53 stay distinct. `offset_sql` is the DOUBLE to add to a centred
// location (mean, quantile, bound) to report it on the column's scale ("" when not centred).
struct CenteredValuesSQL {
	string ctes;
	string offset_sql;
};

static CenteredValuesSQL BuildCenteredValuesSQL(const string &table_ref, const string &col_id,
                                                const LogicalType &column_type) {
	auto centering_type =
	    column_type.id() == LogicalTypeId::INVALID ? string() : ExactCenteringType(column_type.ToString());
	if (centering_type.empty()) {
		return {"__anofox_all_vals AS (SELECT CAST(" + col_id + " AS DOUBLE) AS val FROM " + table_ref + " WHERE " + col_id +
		            " IS NOT NULL), ",
		        ""};
	}
	return {"__anofox_ref AS (SELECT " + CenteringReferenceSQL(col_id, centering_type) + " AS r FROM " + table_ref + "), "
	        "__anofox_all_vals AS (SELECT " + CenteredDoubleSQL(col_id, centering_type, "__anofox_ref.r") + " AS val FROM " + table_ref +
	            ", __anofox_ref WHERE " + col_id + " IS NOT NULL), ",
	        "(SELECT CAST(r AS DOUBLE) FROM __anofox_ref)"};
}

// `centred_sql` shifted back by the offset of BuildCenteredValuesSQL
static string Uncentered(const CenteredValuesSQL &values, const string &centred_sql) {
	return values.offset_sql.empty() ? centred_sql : "(" + values.offset_sql + " + " + centred_sql + ")";
}

// Helper: Generate SQL for zscore metrics using CTE to avoid nested aggregates
static string GenerateZscoreSQL(const string &table_ref, const string &column_name, const LogicalType &column_type,
                                const Value &threshold) {
	string thresh_val = DoubleThresholdSQL(threshold, "3.0");
	string col_id = QuoteSqlIdentifier(column_name);

	// Use CTEs (named __anofox_<step>) to avoid nested aggregate error:
	// 1. vals: the non-NULL values cast to DOUBLE (exact numeric types centred first, see
	//    BuildCenteredValuesSQL; mean is reported on the column's scale)
	// 2. stats: compute mean and stddev (always exactly one row)
	// 3. with_zscore: compute z-score for each row; a constant column (stddev = 0)
	//    or a single row (stddev NULL) yields z-score 0 instead of NaN/NULL
	// 4. summary: driven by stats so exactly one row is returned even for empty input
	// Empty-input semantics: empty/all-NULL input yields one row with total_count = 0,
	// outlier_count = 0, outlier_rate = 0.0, NULL mean/stddev, status 'pass'.
	// NaN/Inf values are left out of the statistics (they would turn mean/stddev into NaN and
	// every row into an "outlier") and counted for the message.
	const string nonfinite_note =
	    "CASE WHEN nonfinite_count > 0 THEN '; ' || CAST(nonfinite_count AS VARCHAR) || ' NaN/Inf value(s) ignored' "
	    "ELSE '' END";
	auto values = BuildCenteredValuesSQL(table_ref, col_id, column_type);
	return "WITH " + values.ctes +
		"__anofox_vals AS (SELECT val FROM __anofox_all_vals WHERE isfinite(val)), "
		"__anofox_stats AS ("
		"SELECT AVG(val) AS centred_mean, " + Uncentered(values, "AVG(val)") + " AS mean, STDDEV(val) AS stddev, COUNT(*) AS total_count, "
		"(SELECT COUNT(*) FROM __anofox_all_vals WHERE NOT isfinite(val)) AS nonfinite_count FROM __anofox_vals"
		"), "
		"__anofox_with_zscore AS ("
		"SELECT CASE WHEN s.stddev IS NULL OR s.stddev = 0 THEN 0.0 "
		"            ELSE ABS((v.val - s.centred_mean) / s.stddev) END AS abs_zscore "
		"FROM __anofox_vals v, __anofox_stats s"
		"), "
		"__anofox_summary AS ("
		"SELECT "
		"  s.mean, s.stddev, s.total_count, s.nonfinite_count, "
		"  (SELECT COUNT(*) FROM __anofox_with_zscore z WHERE z.abs_zscore > " + thresh_val + ") AS outlier_count "
		"FROM __anofox_stats s"
		") "
		"SELECT "
		"CASE WHEN outlier_count = 0 THEN 'pass' ELSE 'fail' END AS status, "
		"mean, "
		"stddev, "
		"outlier_count, "
		"total_count, "
		"COALESCE(CAST(outlier_count AS DOUBLE) / NULLIF(total_count, 0), 0.0) AS outlier_rate, "
		+ thresh_val + " AS threshold, "
		"CASE "
		"  WHEN total_count = 0 THEN "
		"    'No rows to evaluate (column is empty or all NULL)' "
		"  WHEN stddev IS NULL OR stddev = 0 THEN "
		"    'No outliers detected (constant column: standard deviation is 0 or undefined)' "
		"  WHEN outlier_count = 0 THEN "
		"    'No outliers detected (z-score threshold: ' || CAST(" + thresh_val + " AS VARCHAR) || " + nonfinite_note + " || ')' "
		"  ELSE "
		"    CAST(outlier_count AS VARCHAR) || ' outlier(s) detected (' || "
		"    " + RoundedNumberSQL("CAST(outlier_count AS DOUBLE) / total_count * 100") + " || "
		"    '% of ' || CAST(total_count AS VARCHAR) || ' rows' || " + nonfinite_note + " || ')' "
		"END AS message "
		"FROM __anofox_summary";
}

// Helper: Generate SQL for IQR metrics using CTE to avoid nested aggregates
static string GenerateIQRSQL(const string &table_ref, const string &column_name, const LogicalType &column_type,
                             const Value &iqr_multiplier) {
	string mult_val = DoubleThresholdSQL(iqr_multiplier, "1.5");
	string col_id = QuoteSqlIdentifier(column_name);

	// Use CTEs (named __anofox_<step>) to avoid nested aggregate error:
	// 1. vals: the finite non-NULL values cast to DOUBLE (exact numeric types centred first, see
	//    BuildCenteredValuesSQL; quantiles and bounds are reported on the column's scale)
	// 2. stats: compute Q1 and Q3 quantiles (always exactly one row)
	// 3. bounds: derive the outlier bounds from the quantiles
	// 4. summary: driven by bounds so exactly one row is returned even for empty input
	// Empty-input semantics: empty/all-NULL input yields one row with total_count = 0,
	// outlier_count = 0, NULL quantiles/bounds, status 'pass' and an explicit message.
	// NaN/Inf values are left out like in zscore (a NaN would become Q3 and every value an
	// "outlier") and counted for the message.
	const string nonfinite_note =
	    "CASE WHEN nonfinite_count > 0 THEN '; ' || CAST(nonfinite_count AS VARCHAR) || ' NaN/Inf value(s) ignored' "
	    "ELSE '' END";
	auto values = BuildCenteredValuesSQL(table_ref, col_id, column_type);
	return "WITH " + values.ctes +
		"__anofox_vals AS (SELECT val FROM __anofox_all_vals WHERE isfinite(val)), "
		"__anofox_stats AS ("
		"SELECT QUANTILE_CONT(val, 0.25) AS q1, QUANTILE_CONT(val, 0.75) AS q3, COUNT(*) AS total_count, "
		"(SELECT COUNT(*) FROM __anofox_all_vals WHERE NOT isfinite(val)) AS nonfinite_count FROM __anofox_vals"
		"), "
		"__anofox_bounds AS ("
		"SELECT "
		"  q1, "
		"  q3, "
		"  total_count, "
		"  nonfinite_count, "
		"  q1 - " + mult_val + " * (q3 - q1) AS lower_bound, "
		"  q3 + " + mult_val + " * (q3 - q1) AS upper_bound "
		"FROM __anofox_stats"
		"), "
		"__anofox_summary AS ("
		"SELECT "
		"  " + Uncentered(values, "b.q1") + " AS q1, "
		"  " + Uncentered(values, "b.q3") + " AS q3, "
		"  b.q3 - b.q1 AS iqr, "
		"  b.total_count, "
		"  b.nonfinite_count, "
		"  " + Uncentered(values, "b.lower_bound") + " AS lower_bound, "
		"  " + Uncentered(values, "b.upper_bound") + " AS upper_bound, "
		"  (SELECT COUNT(*) FROM __anofox_vals v, __anofox_bounds b2 WHERE v.val < b2.lower_bound OR v.val > b2.upper_bound) AS outlier_count "
		"FROM __anofox_bounds b"
		") "
		"SELECT "
		"CASE WHEN outlier_count = 0 THEN 'pass' ELSE 'fail' END AS status, "
		"q1, "
		"q3, "
		"iqr, "
		"lower_bound, "
		"upper_bound, "
		"outlier_count, "
		"total_count, "
		+ mult_val + " AS multiplier, "
		"CASE "
		"  WHEN total_count = 0 THEN "
		"    'No rows to evaluate (column is empty or all NULL)' "
		"  WHEN outlier_count = 0 THEN "
		"    'No outliers detected by IQR method (bounds: [' || " + RoundedNumberSQL("lower_bound") + " || ', ' || " + RoundedNumberSQL("upper_bound") + " || ']' || " + nonfinite_note + " || ')' "
		"  ELSE "
		"    CAST(outlier_count AS VARCHAR) || ' outlier(s) detected outside bounds [' || " + RoundedNumberSQL("lower_bound") + " || ', ' || " + RoundedNumberSQL("upper_bound") + " || ']' || " + nonfinite_note + " "
		"END AS message "
		"FROM __anofox_summary";
}

static string GenerateSchemaSQL(const string &table_name, const vector<string> &required_columns) {
	string required_array = "[]::VARCHAR[]";
	if (!required_columns.empty()) {
		required_array = "[";
		for (size_t i = 0; i < required_columns.size(); i++) {
			if (i > 0) {
				required_array += ", ";
			}
			required_array += "'" + EscapeSqlStringLiteral(required_columns[i]) + "'";
		}
		required_array += "]::VARCHAR[]";
	}

	return "WITH __anofox_required(col) AS ("
	       "  SELECT unnest(" + required_array + ")"
	       "), __anofox_actual(col) AS ("
	       "  SELECT column_name"
	       "  FROM (DESCRIBE SELECT * FROM " + BuildQueryTableRef(table_name) + ")"
	       "), __anofox_missing AS ("
	       // Column names match case-insensitively, like DuckDB identifiers
	       "  SELECT DISTINCT col FROM __anofox_required r"
	       "  WHERE NOT EXISTS (SELECT 1 FROM __anofox_actual a WHERE lower(a.col) = lower(r.col))"
	       "), __anofox_missing_stats AS ("
	       "  SELECT"
	       "    COALESCE(COUNT(*), 0) AS missing_count,"
	       "    COALESCE(array_agg(col), []::VARCHAR[]) AS missing_columns"
	       "  FROM __anofox_missing"
	       ")"
	       "SELECT"
	       "  CASE WHEN missing_count = 0 THEN 'pass' ELSE 'fail' END AS status,"
	       "  missing_columns,"
	       "  'Table " + EscapeSqlStringLiteral(table_name) + "' || CASE"
	       "    WHEN missing_count = 0 THEN ' has all required columns'"
	       "    ELSE ' is missing ' || CAST(missing_count AS VARCHAR) || ' column(s)'"
	       "  END AS message"
	       " FROM __anofox_missing_stats";
}

// Helper: Generate SQL for freshness metrics
// All timestamps are compared in UTC: the reference time defaults to now() in UTC (UtcNowSQL),
// and a TIMESTAMP WITH TIME ZONE column is read as its UTC instant (UtcTimestampSQL), with and
// without the ICU extension and whatever the session TimeZone. A plain TIMESTAMP column and an
// explicit reference_time are taken as UTC as they are.
static string GenerateFreshnessSQL(const string &table_ref, const string &timestamp_column,
                                   const LogicalType &column_type, const Value &max_age,
                                   const Value &reference_time) {
	// max_age is never NULL here (rejected at bind time)
	string max_age_interval = "'" + EscapeSqlStringLiteral(max_age.ToString()) + "'::INTERVAL";
	string ref_time =
	    reference_time.IsNull() ? UtcNowSQL() : "'" + EscapeSqlStringLiteral(reference_time.ToString()) + "'::TIMESTAMP";
	string col_id = QuoteSqlIdentifier(timestamp_column);
	string age_sql = "EXTRACT(EPOCH FROM (" + ref_time + " - latest_timestamp))::BIGINT";
	// A latest timestamp after the reference time passes (the data is not stale) but is
	// called out: it usually means clock skew or timestamps loaded in the wrong time zone
	string future_note = "CASE WHEN " + age_sql + " < 0 THEN '. Warning: the latest timestamp is ' || "
	                     "CAST(-" + age_sql + " AS VARCHAR) || 's after the reference time; check for clock skew or "
	                     "a time zone mismatch' ELSE '' END";

	// An infinite timestamp (an SCD2 valid_to of the current version) is no update time: it is
	// ignored, and the message says how many rows were
	string infinite = InfiniteTimeSQL(col_id, column_type, "TIMESTAMP");
	string infinite_note = "CASE WHEN infinite_count > 0 THEN '. ' || CAST(infinite_count AS VARCHAR) || "
	                       "' row(s) with an infinite timestamp ignored' ELSE '' END";
	// A text value that is no timestamp is skipped (not a conversion error), and the message
	// says how many were
	const bool is_text = column_type.id() == LogicalTypeId::VARCHAR;
	string timestamp_sql = UtcTimestampSQL(col_id, column_type, is_text);
	string skipped_count = is_text ? "COUNT(*) FILTER (WHERE " + col_id + " IS NOT NULL AND (" + timestamp_sql + ") IS NULL)"
	                               : string("0");
	string skipped_note = "CASE WHEN skipped_count > 0 THEN '. ' || CAST(skipped_count AS VARCHAR) || "
	                      "' row(s) skipped (" + EscapeSqlStringLiteral(timestamp_column) +
	                      " is not a timestamp)' ELSE '' END";

	// Empty-input semantics: an empty table or all-NULL timestamp column yields one row with
	// status 'fail', NULL metric_value/age_seconds and an explicit message (freshness cannot
	// be demonstrated without data).
	return "SELECT "
		"CASE "
		"  WHEN latest_timestamp IS NULL THEN 'fail' "
		"  WHEN latest_timestamp >= threshold_timestamp THEN 'pass' "
		"  ELSE 'fail' "
		"END AS status, "
		"latest_timestamp AS metric_value, "
		"threshold_timestamp AS threshold, "
		+ age_sql + " AS age_seconds, "
		"CASE "
		"  WHEN latest_timestamp IS NULL AND skipped_count > 0 THEN 'No timestamp values found' "
		"  WHEN latest_timestamp IS NULL THEN "
		"    'No timestamp values found (table is empty or column is all NULL)' "
		"  WHEN latest_timestamp >= threshold_timestamp THEN "
		"    'Data is fresh. Latest update: ' || CAST(latest_timestamp AS VARCHAR) || ' (age: ' || CAST(" + age_sql + " AS VARCHAR) || 's)' || " + future_note + " "
		"  ELSE "
		"    'Data is stale. Latest update: ' || CAST(latest_timestamp AS VARCHAR) || ' (age: ' || CAST(" + age_sql + " AS VARCHAR) || 's, max allowed: ' || CAST(EXTRACT(EPOCH FROM " + max_age_interval + ")::BIGINT AS VARCHAR) || 's)' "
		"END || " + skipped_note + " || " + infinite_note + " AS message "
		"FROM (SELECT "
		"  MAX(" + timestamp_sql + ") FILTER (WHERE NOT " + infinite + ") AS latest_timestamp, "
		"  COUNT(*) FILTER (WHERE " + infinite + ") AS infinite_count, "
		"  " + skipped_count + " AS skipped_count, "
		+ ref_time + " - " + max_age_interval + " AS threshold_timestamp "
		"FROM " + table_ref + ")";
}

} // anonymous namespace

//===--------------------------------------------------------------------===//
// Metric Bind Replace Functions
//===--------------------------------------------------------------------===//

static unique_ptr<TableRef> MetricVolumeBindReplace(ClientContext &context, TableFunctionBindInput &input) {
	PostHogTelemetry::Instance().RecordFunctionCall("metric_volume");
	if (input.inputs.size() < 3) {
		throw BinderException("anofox_metric_volume requires 3 arguments: table_name, min_rows, max_rows");
	}

	string table_name = RequireNameArgument(input, 0, "volume", "table_name");
	RequireRelationColumns(context, "volume", table_name);
	ValidateNonNegative(input.inputs[1], "volume", "min_rows");
	ValidateNonNegative(input.inputs[2], "volume", "max_rows");
	ValidateThresholdOrder(input.inputs[1], input.inputs[2], "volume", "min_rows", "max_rows");
	string table_ref = BuildQueryTableRef(table_name);
	string sql = GenerateVolumeSQL(table_ref, input.inputs[1], input.inputs[2]);
	return ParseSubquery(sql, context, "Failed to parse volume metric query");
}

static unique_ptr<TableRef> MetricNullRateBindReplace(ClientContext &context, TableFunctionBindInput &input) {
	PostHogTelemetry::Instance().RecordFunctionCall("metric_null_rate");
	if (input.inputs.size() < 3) {
		throw BinderException("anofox_metric_null_rate requires 3 arguments: table_name, column_name, max_null_rate");
	}

	string table_name = RequireNameArgument(input, 0, "null_rate", "table_name");
	string column_name = RequireNameArgument(input, 1, "null_rate", "column_name");
	RequireNonNullArgument(input, 2, "null_rate", "max_null_rate");
	ValidateRate(input.inputs[2], "null_rate", "max_null_rate");
	RequireRelationColumns(context, "null_rate", table_name, {column_name});
	string table_ref = BuildQueryTableRef(table_name);
	string sql = GenerateNullRateSQL(table_ref, column_name, input.inputs[2]);
	return ParseSubquery(sql, context, "Failed to parse null rate metric query");
}

static unique_ptr<TableRef> MetricDistinctCountBindReplace(ClientContext &context, TableFunctionBindInput &input) {
	PostHogTelemetry::Instance().RecordFunctionCall("metric_distinct_count");
	if (input.inputs.size() < 4) {
		throw BinderException("anofox_metric_distinct_count requires 4 arguments: table_name, column_name, min_distinct, max_distinct");
	}

	string table_name = RequireNameArgument(input, 0, "distinct_count", "table_name");
	string column_name = RequireNameArgument(input, 1, "distinct_count", "column_name");
	ValidateNonNegative(input.inputs[2], "distinct_count", "min_distinct");
	ValidateNonNegative(input.inputs[3], "distinct_count", "max_distinct");
	ValidateThresholdOrder(input.inputs[2], input.inputs[3], "distinct_count", "min_distinct", "max_distinct");
	RequireRelationColumns(context, "distinct_count", table_name, {column_name});
	string table_ref = BuildQueryTableRef(table_name);
	string sql = GenerateDistinctCountSQL(table_ref, column_name, input.inputs[2], input.inputs[3]);
	return ParseSubquery(sql, context, "Failed to parse distinct count metric query");
}

static unique_ptr<TableRef> MetricZscoreBindReplace(ClientContext &context, TableFunctionBindInput &input) {
	PostHogTelemetry::Instance().RecordFunctionCall("metric_zscore");
	if (input.inputs.size() < 3) {
		throw BinderException("anofox_metric_zscore requires 3 arguments: table_name, column_name, threshold");
	}

	string table_name = RequireNameArgument(input, 0, "zscore", "table_name");
	string column_name = RequireNameArgument(input, 1, "zscore", "column_name");
	RequireNonNullArgument(input, 2, "zscore", "threshold");
	ValidateFiniteDouble(input.inputs[2], "zscore", "threshold");
	if (!input.inputs[2].IsNull() && input.inputs[2].GetValue<double>() <= 0) {
		throw BinderException("zscore: threshold must be positive (got %s)", input.inputs[2].ToString());
	}
	RequireRelationColumns(context, "zscore", table_name, {column_name});
	RequireNumericColumn(context, "zscore", table_name, column_name);
	string table_ref = BuildQueryTableRef(table_name);
	string sql = GenerateZscoreSQL(table_ref, column_name, LookupColumnType(context, table_name, column_name),
	                               input.inputs[2]);
	return ParseSubquery(sql, context, "Failed to parse zscore metric query");
}

static unique_ptr<TableRef> MetricIQRBindReplace(ClientContext &context, TableFunctionBindInput &input) {
	PostHogTelemetry::Instance().RecordFunctionCall("metric_iqr");
	if (input.inputs.size() < 3) {
		throw BinderException("anofox_metric_iqr requires 3 arguments: table_name, column_name, iqr_multiplier");
	}

	string table_name = RequireNameArgument(input, 0, "iqr", "table_name");
	string column_name = RequireNameArgument(input, 1, "iqr", "column_name");
	RequireNonNullArgument(input, 2, "iqr", "iqr_multiplier");
	ValidateFiniteDouble(input.inputs[2], "iqr", "iqr_multiplier");
	ValidateNonNegative(input.inputs[2], "iqr", "iqr_multiplier");
	RequireRelationColumns(context, "iqr", table_name, {column_name});
	RequireNumericColumn(context, "iqr", table_name, column_name);
	string table_ref = BuildQueryTableRef(table_name);
	string sql = GenerateIQRSQL(table_ref, column_name, LookupColumnType(context, table_name, column_name),
	                            input.inputs[2]);
	return ParseSubquery(sql, context, "Failed to parse IQR metric query");
}

static unique_ptr<TableRef> MetricSchemaBindReplace(ClientContext &context, TableFunctionBindInput &input) {
	PostHogTelemetry::Instance().RecordFunctionCall("metric_schema");
	if (input.inputs.size() < 2) {
		throw BinderException("anofox_metric_schema requires 2 arguments: table_name, required_columns");
	}

	string table_name = RequireNameArgument(input, 0, "schema_check", "table_name");
	RequireNonNullArgument(input, 1, "schema_check", "required_columns");
	// The required columns are what the check asserts: a missing one is a 'fail' row, not an error
	RequireRelationColumns(context, "schema_check", table_name);
	vector<string> required_columns;
	if (input.inputs[1].type().id() == LogicalTypeId::LIST) {
		auto &list_children = ListValue::GetChildren(input.inputs[1]);
		for (auto &child : list_children) {
			if (!child.IsNull()) {
				required_columns.push_back(child.ToString());
			}
		}
	}
	AnofoxTrace(AnofoxLogLevel::Debug,
	            "metric_schema: table='" + table_name + "', required=" +
	                std::to_string(required_columns.size()));
	string sql = GenerateSchemaSQL(table_name, required_columns);
	return ParseSubquery(sql, context, "Failed to parse schema metric query");
}

// The reference_time of freshness as a plain UTC TIMESTAMP (NULL stays NULL): an instant
// (TIMESTAMP WITH TIME ZONE, e.g. now()) is taken as its UTC time whatever the session TimeZone;
// a DATE is its midnight; a string is cast to TIMESTAMP. Any other type is a binder error.
static Value NormalizeReferenceTime(const Value &reference_time) {
	if (reference_time.IsNull()) {
		return Value(LogicalType(LogicalTypeId::TIMESTAMP));
	}
	switch (reference_time.type().id()) {
	case LogicalTypeId::TIMESTAMP_TZ:
		return Value::TIMESTAMP(timestamp_t(reference_time.GetValueUnsafe<int64_t>()));
	case LogicalTypeId::TIMESTAMP:
	case LogicalTypeId::TIMESTAMP_SEC:
	case LogicalTypeId::TIMESTAMP_MS:
	case LogicalTypeId::TIMESTAMP_NS:
	case LogicalTypeId::DATE:
	case LogicalTypeId::VARCHAR:
		try {
			return reference_time.DefaultCastAs(LogicalType(LogicalTypeId::TIMESTAMP));
		} catch (std::exception &) {
			throw BinderException("freshness: reference_time '%s' is not a valid timestamp", reference_time.ToString());
		}
	default:
		throw BinderException("freshness: reference_time must be a TIMESTAMP or TIMESTAMP WITH TIME ZONE, got %s",
		                      reference_time.type().ToString());
	}
}

static unique_ptr<TableRef> MetricFreshnessBindReplace(ClientContext &context, TableFunctionBindInput &input) {
	PostHogTelemetry::Instance().RecordFunctionCall("metric_freshness");
	if (input.inputs.size() < 3) {
		throw BinderException("anofox_metric_freshness requires at least 3 arguments: table_name, timestamp_column, max_age");
	}

	string table_name = RequireNameArgument(input, 0, "freshness", "table_name");
	string timestamp_column = RequireNameArgument(input, 1, "freshness", "timestamp_column");
	RequireNonNullArgument(input, 2, "freshness", "max_age");
	Value max_age = input.inputs[2];
	// NULL reference_time = the current UTC time
	Value reference_time = (input.inputs.size() > 3) ? input.inputs[3] : Value();
	reference_time = NormalizeReferenceTime(reference_time);
	if (!reference_time.IsNull() &&
	    !Value::IsFinite(reference_time.DefaultCastAs(LogicalType(LogicalTypeId::TIMESTAMP)).GetValue<timestamp_t>())) {
		throw BinderException("freshness: reference_time must be a finite timestamp");
	}

	string table_ref = BuildQueryTableRef(table_name);
	auto column = RequireRelationColumns(context, "freshness", table_name, {timestamp_column})[0];
	if (!IsTimeColumnType(column.type)) {
		throw BinderException("freshness: timestamp_column '%s' %s", column.name,
		                      TimeColumnTypeError(column.type, "timestamps"));
	}
	auto &column_type = column.type;
	string sql = GenerateFreshnessSQL(table_ref, timestamp_column, column_type, max_age, reference_time);
	return ParseSubquery(sql, context, "Failed to parse freshness metric query");
}

//===--------------------------------------------------------------------===//
// Shared parts of the anomaly functions (see anofox_metric.hpp)
//===--------------------------------------------------------------------===//

namespace anomaly {

const Value *FindOption(const TableFunctionBindInput &input, idx_t position, const string &name) {
	const Value *value = position < input.inputs.size()
	                         ? &input.inputs[position]
	                         : duckdb_compat::FindNamedParameter(input.named_parameters, name);
	return value && !value->IsNull() ? value : nullptr;
}

vector<string> ParseColumnNamesArgument(const TableFunctionBindInput &input, idx_t index, const string &function_name,
                                        const string &argument_name) {
	// Rejects a missing or NULL argument
	const string text = RequireNonNullArgument(input, index, function_name, argument_name);
	auto &value = input.inputs[index];
	vector<string> names;
	if (value.type().id() == LogicalTypeId::LIST) {
		for (auto &entry : ListValue::GetChildren(value)) {
			if (entry.IsNull()) {
				throw BinderException("%s: %s must not contain NULL", function_name, argument_name);
			}
			if (entry.type().id() != LogicalTypeId::VARCHAR) {
				throw BinderException("%s: %s must be a list of column names (VARCHAR), got %s", function_name,
				                      argument_name, value.type().ToString());
			}
			names.push_back(entry.ToString());
		}
	} else if (value.type().id() == LogicalTypeId::VARCHAR) {
		names = ParseCommaSeparatedColumns(text);
	} else {
		throw BinderException("%s: %s must be a VARCHAR or VARCHAR[] list of column names, got %s", function_name,
		                      argument_name, value.type().ToString());
	}
	if (names.empty()) {
		throw BinderException("%s: %s must contain at least one column", function_name, argument_name);
	}
	return names;
}

InputSchema InputSchema::FromQuery(const TableFunctionBindInput &input) {
	InputSchema schema;
	for (idx_t i = 0; i < input.input_table_types.size(); i++) {
		schema.names.push_back(duckdb_compat::Str(input.input_table_names[i]));
		schema.types.push_back(input.input_table_types[i]);
	}
	return schema;
}

InputSchema InputSchema::FromTable(ClientContext &context, const string &function_name, const string &table_name) {
	InputSchema schema;
	for (auto &column : RequireRelationColumns(context, function_name, table_name, {}, /*all_when_empty=*/true)) {
		schema.names.push_back(column.name);
		schema.types.push_back(column.type);
	}
	return schema;
}

bool IsCategoricalType(const LogicalType &type) {
	return type.id() == LogicalTypeId::VARCHAR || type.id() == LogicalTypeId::ENUM;
}

vector<idx_t> ResolveFeatureColumns(const string &function_name, const string &table_name, const InputSchema &schema,
                                    const vector<string> &requested, bool allow_categorical) {
	auto columns = MatchColumnNames(function_name, table_name, schema.names, requested);
	std::vector<string> names;
	for (auto column : columns) {
		auto &type = schema.types[column];
		const bool numeric = type.IsNumeric() || type.id() == LogicalTypeId::BOOLEAN;
		if (!numeric && !(allow_categorical && IsCategoricalType(type))) {
			throw BinderException("%s: column '%s' must be %s, got %s", function_name, schema.names[column],
			                      allow_categorical ? "numeric or categorical (VARCHAR)" : "numeric", type.ToString());
		}
		names.push_back(schema.names[column]);
	}
	RejectDuplicateColumns(function_name, names);
	return columns;
}

FeatureReader::FeatureReader(ClientContext &context, const vector<idx_t> &columns,
                             const std::vector<bool> &is_categorical)
    : columns_(columns), formats_(columns.size()) {
	vector<LogicalType> types;
	for (idx_t i = 0; i < columns.size(); i++) {
		types.push_back(LogicalType(is_categorical[i] ? LogicalTypeId::VARCHAR : LogicalTypeId::DOUBLE));
	}
	cast_chunk_.Initialize(context, types);
}

void FeatureReader::Load(DataChunk &input) {
	const idx_t count = input.size();
	std::vector<Vector *> sources;
	cast_chunk_.Reset();
	for (idx_t i = 0; i < columns_.size(); i++) {
		auto &source = input.data[columns_[i]];
		auto &target = cast_chunk_.data[i];
		if (source.GetType().id() == target.GetType().id()) {
			sources.push_back(&source);
			continue;
		}
		VectorOperations::DefaultCast(source, target, count);
		sources.push_back(&target);
	}
	duckdb_compat::SetChildCardinality(cast_chunk_, count);
	for (idx_t i = 0; i < columns_.size(); i++) {
		sources[i]->ToUnifiedFormat(count, formats_[i]);
	}
}

void RejectRowsAfterFit(const string &function_name, bool fitted, const DataChunk &input) {
	if (fitted && input.size() > 0) {
		throw InvalidInputException(
		    "%s: the input query delivers its rows in several parts (UNION ALL, RIGHT or FULL JOIN); add an ORDER BY to "
		    "it, or store its result in a table first",
		    function_name);
	}
}

size_t ModelThreads(ClientContext &context) {
	return static_cast<size_t>(MaxValue<int64_t>(1, TaskScheduler::GetScheduler(context).NumberOfThreads()));
}

string VarcharSQL(const string &value) {
	return "'" + EscapeSqlStringLiteral(value) + "'";
}

string VarcharListSQL(const vector<string> &values) {
	string sql;
	for (auto &value : values) {
		sql += (sql.empty() ? "" : ", ") + VarcharSQL(value);
	}
	return "[" + sql + "]";
}

string BigintSQL(int64_t value) {
	// Not <value>::BIGINT, which negates after the cast and so fails for the smallest BIGINT
	return "CAST(" + std::to_string(value) + " AS BIGINT)";
}

string DoubleSQL(double value) {
	// The exponent makes the literal a DOUBLE; without one it would be a DECIMAL first, which
	// can round differently
	std::ostringstream sql;
	sql.imbue(std::locale::classic());
	sql << std::scientific << std::setprecision(17) << value;
	return "CAST(" + sql.str() + " AS DOUBLE)";
}

// Whether `table_name` is a table of a DuckDB database, whose scan is a single pipeline
static bool IsBaseTable(ClientContext &context, const string &table_name) {
	try {
		auto entry = LookupRelationEntry(context, table_name);
		return entry && entry->type == CatalogType::TABLE_ENTRY && entry->ParentCatalog().IsDuckCatalog();
	} catch (const std::exception &) {
		return false;
	}
}

unique_ptr<TableRef> CallQueryFunction(ClientContext &context, const string &function_name, const string &table_name,
                                       const vector<string> &input_columns, const string &columns_sql,
                                       const vector<std::pair<string, string>> &options) {
	string select_list;
	vector<string> selected;
	for (auto &column : input_columns) {
		const bool repeated = std::any_of(selected.begin(), selected.end(),
		                                  [&](const string &name) { return StringUtil::CIEquals(name, column); });
		if (!repeated) {
			selected.push_back(column);
			select_list += (select_list.empty() ? "" : ", ") + QuoteSqlIdentifier(column);
		}
	}

	string source = "SELECT " + select_list + " FROM " + BuildQueryTableRef(table_name);
	if (!IsBaseTable(context, table_name)) {
		// A view can contain a UNION ALL or an outer join, which the in-out function cannot read
		// directly (RejectRowsAfterFit). The ORDER BY collects all rows first, in scan order.
		string row_alias = "__anofox_row";
		while (std::any_of(selected.begin(), selected.end(),
		                   [&](const string &name) { return StringUtil::CIEquals(name, row_alias); })) {
			row_alias += "_";
		}
		source = "SELECT " + select_list + " FROM (SELECT " + select_list + ", row_number() OVER () AS " + row_alias +
		         " FROM " + BuildQueryTableRef(table_name) + ") ORDER BY " + row_alias;
	}
	string sql = "SELECT * FROM anofox_tab_" + function_name + "_query((" + source + "), " + columns_sql;
	for (auto &option : options) {
		sql += ", " + option.first + " := " + option.second;
	}
	sql += ")";
	AnofoxTrace(AnofoxLogLevel::Debug, function_name + ": " + sql);
	return ParseSubquery(sql, context, function_name + ": failed to parse the generated query");
}

static vector<string> ParameterNames(const vector<Parameter> &parameters) {
	vector<string> names;
	for (auto &parameter : parameters) {
		names.push_back(parameter.name);
	}
	return names;
}

void RegisterTableNameFunction(ExtensionLoader &loader, const string &name, const vector<Parameter> &parameters,
                               idx_t min_arity, const vector<Parameter> &named_only,
                               table_function_bind_replace_t bind_replace, FunctionDescription description) {
	const string full_name = "anofox_tab_" + name;
	TableFunctionSet set(duckdb_compat::FunctionName(full_name));
	for (idx_t arity = min_arity; arity <= parameters.size(); ++arity) {
		vector<LogicalType> positional;
		for (idx_t i = 0; i < arity; i++) {
			positional.push_back(parameters[i].type);
		}
		TableFunction function(duckdb_compat::FunctionName(full_name), std::move(positional), nullptr, nullptr);
		function.bind_replace = bind_replace;
		// A name must not be both positional and named: DuckDB 2.0 rejects such a signature
		for (idx_t i = arity; i < parameters.size(); i++) {
			duckdb_compat::AddNamedParameter(function, parameters[i].name, parameters[i].type);
		}
		for (auto &parameter : named_only) {
			duckdb_compat::AddNamedParameter(function, parameter.name, parameter.type);
		}
		AddIdColumnParameter(function);
		set.AddFunction(std::move(function));
	}
	description.parameter_names = ParameterNames(parameters);
	RegisterTableFunctionSetWithAlias(loader, std::move(set), name, {std::move(description)});
}

void RegisterQueryFunction(ExtensionLoader &loader, const string &name, const Parameter &columns,
                           const vector<Parameter> &named, table_function_bind_t bind,
                           table_function_init_global_t init, table_in_out_function_t collect,
                           table_in_out_function_final_t finalize, FunctionDescription description) {
	vector<LogicalType> positional = {LogicalType(LogicalTypeId::TABLE), columns.type};
	TableFunction function(duckdb_compat::FunctionName("anofox_tab_" + name + "_query"), std::move(positional), nullptr,
	                       bind, init);
	function.in_out_function = collect;
	function.in_out_function_final = finalize;
	// row_id is the position of a row in the input: read it in order, on one thread (the global
	// states keep the default MaxThreads() of 1)
	function.order_preservation_type = OrderPreservationType::FIXED_ORDER;
	for (auto &parameter : named) {
		duckdb_compat::AddNamedParameter(function, parameter.name, parameter.type);
	}
	AddIdColumnParameter(function);
	description.parameter_names = {"input_table", columns.name};
	RegisterTableFunctionWithAlias(loader, std::move(function), name + "_query", {std::move(description)});
}

} // namespace anomaly

using anomaly::FindOption;
using anomaly::InputSchema;
using anomaly::OptionOr;

//===--------------------------------------------------------------------===//
// Isolation Forest Table Function - Actual C++ Execution
//===--------------------------------------------------------------------===//

// The parameters of an isolation forest call, validated
struct IsolationForestParameters {
	size_t n_trees = 100;
	size_t sample_size = 256;
	double contamination = 0.1;
	string output_mode;  // "summary" or "scores"
	uint64_t seed = 0;
	bool has_seed = false;
	size_t ndim = 1;                                      // Extended IF: hyperplane dimensions (1=axis-aligned)
	CoefType coef_type = CoefType::Uniform;               // Extended IF: coefficient distribution
	ScoringMetric scoring_metric = ScoringMetric::Depth;  // Scoring method: depth, density, adj_depth
	string weight_column;                                 // Optional weight column name (empty = uniform)
	size_t ntry = 1;                                      // SCiForest: split candidates to evaluate (1=random IF)
	double prob_pick_avg_gain = 0.0;                      // SCiForest: probability of the best-gain split (0=random)

	bool HasWeightColumn() const {
		return !weight_column.empty();
	}
};

// Bind data for isolation_forest_query and isolation_forest_mv_query (immutable after bind)
struct IsolationForestBindData : public TableFunctionData {
	string function_name;
	bool is_multivariate = false;
	IsolationForestParameters parameters;
	vector<string> column_names;
	vector<idx_t> read_columns;         // Input columns to read: the features, then the weight column (if any)
	std::vector<bool> is_categorical;   // Per read column
	bool use_mixed_path = false;        // FitMixed/ScoreBatchMixed instead of the numeric matrix
	IdColumn id_column;                 // Optional pass-through identifier ('scores' mode)
	idx_t id_col_idx = DConstants::INVALID_INDEX;
};

// Global state for isolation forest execution: the collected input, then the scores
struct IsolationForestGlobalState : public GlobalTableFunctionState {
	std::mutex lock;       // Pipelines of one input (UNION ALL) can overlap
	bool computed = false;
	idx_t current_row = 0;

	// Collected input. Rows with a +-Inf feature are counted in non_finite_rows only.
	unique_ptr<anomaly::FeatureReader> reader;
	SelectionVector scored_rows;
	int64_t source_row = 0;
	size_t n_finite = 0;
	double finite_sum = 0.0;             // univariate only
	std::vector<double> flat_data;       // numeric path: row-major matrix of the finite rows
	std::vector<ColumnInfo> column_info; // mixed path
	std::vector<ColumnData> column_data; // mixed path
	std::vector<double> sample_weights;  // mixed path, with a weight column
	std::vector<bool> non_finite_rows;   // per scored row: +-Inf in a numeric feature

	// Per scored row, in scan order; filled in 'scores' mode only
	std::vector<double> first_column_values; // univariate only ("value" output column)
	std::vector<int64_t> source_row_ids;     // 1-based scan position ("row_id")
	unique_ptr<IdColumnBuffer> ids;          // id_column values (nullptr without id_column)

	// Model outputs
	std::vector<double> scores;
	std::vector<bool> anomaly_flags;           // is_anomaly per scored row
	double threshold = 0.0;
	int64_t total_count = 0;
	int64_t outlier_count = 0;
	double avg_value = 0.0;
	bool avg_is_null = false;  // no scored row has a finite value
};

// Classifies the numeric feature values of one row for the isolation forest:
// a NaN in any feature skips the row like NULL; +-Inf in any feature makes the
// row an anomaly that is scored 1.0 and kept out of the trees.
enum class IsolationRowKind : uint8_t { FINITE, NON_FINITE_ANOMALY, SKIPPED_NAN };

// Merges the model scores of the finite rows with the rows forced to score 1.0
// (+-Inf), in scan order, and derives the anomaly flags and counts.
static void FinishIsolationForestScores(IsolationForestGlobalState &state, const IsolationForest *forest,
                                        const std::vector<double> &finite_scores,
                                        const std::vector<bool> &non_finite_rows, double finite_sum,
                                        bool univariate) {
	const size_t n_rows = non_finite_rows.size();
	state.total_count = static_cast<int64_t>(n_rows);
	const size_t n_finite = finite_scores.size();
	if (univariate) {
		if (n_finite > 0) {
			state.avg_value = finite_sum / static_cast<double>(n_finite);
		} else {
			// No finite value scored (empty table, all NULL/NaN, or only +-Inf): NULL, as documented
			state.avg_value = 0.0;
			state.avg_is_null = true;
		}
	}
	state.threshold = forest ? forest->ComputeThreshold(finite_scores) : std::numeric_limits<double>::infinity();

	state.scores.clear();
	state.scores.reserve(n_rows);
	state.anomaly_flags.clear();
	state.anomaly_flags.reserve(n_rows);
	size_t next_finite = 0;
	for (size_t r = 0; r < n_rows; ++r) {
		if (non_finite_rows[r]) {
			state.scores.push_back(1.0);
			state.anomaly_flags.push_back(true);
		} else {
			double score = finite_scores[next_finite++];
			state.scores.push_back(score);
			state.anomaly_flags.push_back(IsolationForest::IsAnomaly(score, state.threshold));
		}
	}
	state.outlier_count =
	    static_cast<int64_t>(std::count(state.anomaly_flags.begin(), state.anomaly_flags.end(), true));
	if (anofox::AnofoxTraceConfig::Get().ShouldLog(anofox::AnofoxLogLevel::Debug)) {
		anofox::AnofoxTrace(anofox::AnofoxLogLevel::Debug,
		                    "isolation_forest: " + std::to_string(n_rows) + " scored rows (" + std::to_string(n_finite) +
		                        " finite, " + std::to_string(n_rows - n_finite) + " +-Inf), threshold " +
		                        std::to_string(state.threshold) + ", " + std::to_string(state.outlier_count) +
		                        " anomalies");
	}
}

// Initialize global state
static unique_ptr<GlobalTableFunctionState> IsolationForestInit(ClientContext &context, TableFunctionInitInput &input) {
	auto &bind_data = input.bind_data->Cast<IsolationForestBindData>();
	auto state = make_uniq<IsolationForestGlobalState>();
	state->reader = make_uniq<anomaly::FeatureReader>(context, bind_data.read_columns, bind_data.is_categorical);
	state->scored_rows.Initialize(STANDARD_VECTOR_SIZE);
	if (bind_data.use_mixed_path) {
		for (idx_t i = 0; i < bind_data.column_names.size(); ++i) {
			const auto type = bind_data.is_categorical[i] ? FeatureType::CATEGORICAL : FeatureType::NUMERIC;
			ColumnInfo info;
			info.type = type;
			info.name = bind_data.column_names[i];
			state->column_info.push_back(std::move(info));
			state->column_data.emplace_back(type);
		}
	}
	if (bind_data.id_column.Enabled()) {
		state->ids = make_uniq<IdColumnBuffer>(context, bind_data.id_column.type);
	}
	return state;
}

// Parameters of both isolation forest functions, positional (from index 2 on) or named, with
// their defaults for an absent or NULL value. Integers are read as signed int64_t and
// range-checked BEFORE casting to size_t, so negative values are rejected instead of
// wrapping; doubles must be finite.
static IsolationForestParameters ParseIsolationForestParameters(const TableFunctionBindInput &input,
                                                                const string &function_name, bool is_multivariate,
                                                                size_t n_columns) {
	IsolationForestParameters result;
	int64_t n_trees_val = OptionOr<int64_t>(input, 2, "n_trees", 100);
	int64_t sample_size_val = OptionOr<int64_t>(input, 3, "sample_size", 256);
	const double contamination = OptionOr<double>(input, 4, "contamination", 0.1);
	const string output_mode = OptionOr<string>(input, 5, "output_mode", "summary");

	// Any signed value is an acceptable seed
	if (auto seed = FindOption(input, 6, "seed")) {
		result.seed = static_cast<uint64_t>(seed->GetValue<int64_t>());
		result.has_seed = true;
	}

	if (n_trees_val < 1 || n_trees_val > 500) {
		throw BinderException(function_name + ": n_trees must be between 1 and 500");
	}
	if (sample_size_val < 1 || sample_size_val > 10000) {
		throw BinderException(function_name + ": sample_size must be between 1 and 10000");
	}
	if (!std::isfinite(contamination) || contamination < 0.0 || contamination > 0.5) {
		throw BinderException(function_name + ": contamination must be between 0.0 and 0.5 (finite)");
	}

	result.output_mode = NormalizeAnomalyOutputMode(output_mode, "scores", function_name);
	result.n_trees = static_cast<size_t>(n_trees_val);
	result.sample_size = static_cast<size_t>(sample_size_val);
	result.contamination = contamination;
	if (!is_multivariate) {
		return result;
	}

	if (auto ndim = FindOption(input, 7, "ndim")) {
		int64_t ndim_val = ndim->GetValue<int64_t>();
		if (ndim_val < 1) {
			throw BinderException(function_name + ": ndim must be >= 1");
		}
		// A hyperplane cannot combine more columns than there are (duplicates are rejected
		// when the columns are resolved)
		if (static_cast<uint64_t>(ndim_val) > n_columns) {
			throw BinderException("%s: ndim (%s) must not exceed the number of columns (%s)", function_name,
			                      std::to_string(ndim_val), std::to_string(n_columns));
		}
		result.ndim = static_cast<size_t>(ndim_val);
	}

	const string coef_type = LowerOption(OptionOr<string>(input, 8, "coef_type", "uniform"));
	if (coef_type == "normal") {
		result.coef_type = CoefType::Normal;
	} else if (coef_type != "uniform") {
		throw BinderException(function_name + ": coef_type must be 'uniform' or 'normal'");
	}

	const string scoring_metric = LowerOption(OptionOr<string>(input, 9, "scoring_metric", "depth"));
	if (scoring_metric == "density") {
		result.scoring_metric = ScoringMetric::Density;
	} else if (scoring_metric == "adj_depth") {
		result.scoring_metric = ScoringMetric::AdjDepth;
	} else if (scoring_metric != "depth") {
		throw BinderException(function_name + ": scoring_metric must be 'depth', 'density', or 'adj_depth'");
	}

	// An empty name means no weights
	result.weight_column = OptionOr<string>(input, 10, "weight_column", "");

	const int64_t ntry_val = OptionOr<int64_t>(input, 11, "ntry", 1);
	if (ntry_val < 1) {
		throw BinderException(function_name + ": ntry must be >= 1");
	}
	result.ntry = static_cast<size_t>(ntry_val);

	const double prob_pick_avg_gain = OptionOr<double>(input, 12, "prob_pick_avg_gain", 0.0);
	if (!std::isfinite(prob_pick_avg_gain) || prob_pick_avg_gain < 0.0 || prob_pick_avg_gain > 1.0) {
		throw BinderException(function_name + ": prob_pick_avg_gain must be between 0.0 and 1.0 (finite)");
	}
	result.prob_pick_avg_gain = prob_pick_avg_gain;
	return result;
}

// Output schema of both isolation forest functions, without the id column
static void DefineIsolationForestSchema(const string &output_mode, bool is_multivariate,
                                        vector<LogicalType> &return_types, duckdb_compat::BindNames &names) {
	const auto add = [&](const char *name, LogicalTypeId type) {
		names.emplace_back(name);
		return_types.emplace_back(LogicalType(type));
	};
	if (output_mode == "scores") {
		add("row_id", LogicalTypeId::BIGINT);
		if (!is_multivariate) {
			add("value", LogicalTypeId::DOUBLE);
		}
		add("anomaly_score", LogicalTypeId::DOUBLE);
		add("is_anomaly", LogicalTypeId::BOOLEAN);
		return;
	}
	add("status", LogicalTypeId::VARCHAR);
	add("outlier_count", LogicalTypeId::BIGINT);
	add("total_count", LogicalTypeId::BIGINT);
	if (is_multivariate) {
		add("n_columns", LogicalTypeId::INTEGER);
	} else {
		add("avg_value", LogicalTypeId::DOUBLE);
	}
	add("contamination", LogicalTypeId::DOUBLE);
	add("n_trees", LogicalTypeId::INTEGER);
	add("message", LogicalTypeId::VARCHAR);
}

// The columns argument of a univariate (one name, taken as it is) or multivariate function
static vector<string> RequestedFeatureColumns(const TableFunctionBindInput &input, const string &function_name,
                                              bool is_multivariate) {
	if (is_multivariate) {
		return anomaly::ParseColumnNamesArgument(input, 1, function_name, "column_names");
	}
	return {RequireNonNullArgument(input, 1, function_name, "column_name")};
}

// isolation_forest and isolation_forest_mv: validate the call against the table, then run the
// *_query function on it
static unique_ptr<TableRef> ReplaceIsolationForest(ClientContext &context, TableFunctionBindInput &input,
                                                   const string &function_name, bool is_multivariate) {
	const string table_name = RequireNonNullArgument(input, 0, function_name, "table_name");
	const auto requested = RequestedFeatureColumns(input, function_name, is_multivariate);
	const auto parameters = ParseIsolationForestParameters(input, function_name, is_multivariate, requested.size());

	const auto schema = InputSchema::FromTable(context, function_name, table_name);
	vector<string> features;
	for (auto column :
	     anomaly::ResolveFeatureColumns(function_name, table_name, schema, requested, is_multivariate)) {
		features.push_back(schema.names[column]);
	}
	vector<string> input_columns = features;
	vector<std::pair<string, string>> options = {
	    {"n_trees", anomaly::BigintSQL(static_cast<int64_t>(parameters.n_trees))},
	    {"sample_size", anomaly::BigintSQL(static_cast<int64_t>(parameters.sample_size))},
	    {"contamination", anomaly::DoubleSQL(parameters.contamination)},
	    {"output_mode", anomaly::VarcharSQL(parameters.output_mode)}};
	if (parameters.has_seed) {
		options.emplace_back("seed", anomaly::BigintSQL(static_cast<int64_t>(parameters.seed)));
	}
	if (is_multivariate) {
		const char *metric = parameters.scoring_metric == ScoringMetric::Density    ? "density"
		                     : parameters.scoring_metric == ScoringMetric::AdjDepth ? "adj_depth"
		                                                                            : "depth";
		options.emplace_back("ndim", anomaly::BigintSQL(static_cast<int64_t>(parameters.ndim)));
		options.emplace_back("coef_type",
		                     anomaly::VarcharSQL(parameters.coef_type == CoefType::Normal ? "normal" : "uniform"));
		options.emplace_back("scoring_metric", anomaly::VarcharSQL(metric));
		options.emplace_back("ntry", anomaly::BigintSQL(static_cast<int64_t>(parameters.ntry)));
		options.emplace_back("prob_pick_avg_gain", anomaly::DoubleSQL(parameters.prob_pick_avg_gain));
	}
	if (parameters.HasWeightColumn()) {
		const auto weight = anomaly::ResolveFeatureColumns(function_name, table_name, schema,
		                                                   {parameters.weight_column}, false)[0];
		input_columns.push_back(schema.names[weight]);
		options.emplace_back("weight_column", anomaly::VarcharSQL(schema.names[weight]));
	}

	const auto id_column =
	    BindIdColumn(context, input, function_name, table_name, parameters.output_mode == "scores", "scores");
	if (id_column.Enabled()) {
		// Reports a name that collides with an output column under this function's name
		vector<LogicalType> return_types;
		duckdb_compat::BindNames names;
		DefineIsolationForestSchema(parameters.output_mode, is_multivariate, return_types, names);
		InsertIdColumn(id_column, function_name, return_types, names);
		input_columns.push_back(id_column.name);
		options.emplace_back("id_column", anomaly::VarcharSQL(id_column.name));
	}
	return anomaly::CallQueryFunction(context, function_name, table_name, input_columns,
	                                  is_multivariate ? anomaly::VarcharListSQL(features)
	                                                  : anomaly::VarcharSQL(features[0]),
	                                  options);
}

static unique_ptr<TableRef> IsolationForestBindReplace(ClientContext &context, TableFunctionBindInput &input) {
	MarkStatementAlwaysRebind(input);
	return ReplaceIsolationForest(context, input, "isolation_forest", false);
}

static unique_ptr<TableRef> IsolationForestMultivariateBindReplace(ClientContext &context,
                                                                   TableFunctionBindInput &input) {
	MarkStatementAlwaysRebind(input);
	return ReplaceIsolationForest(context, input, "isolation_forest_mv", true);
}

static unique_ptr<FunctionData> BindIsolationForestQuery(TableFunctionBindInput &input, const string &function_name,
                                                         bool is_multivariate, vector<LogicalType> &return_types,
                                                         duckdb_compat::BindNames &names) {
	auto bind_data = make_uniq<IsolationForestBindData>();
	bind_data->function_name = function_name;
	bind_data->is_multivariate = is_multivariate;
	const auto requested = RequestedFeatureColumns(input, function_name, is_multivariate);
	bind_data->parameters = ParseIsolationForestParameters(input, function_name, is_multivariate, requested.size());
	auto &parameters = bind_data->parameters;

	const auto schema = InputSchema::FromQuery(input);
	bind_data->read_columns =
	    anomaly::ResolveFeatureColumns(function_name, "input_table", schema, requested, is_multivariate);
	bool has_categorical = false;
	for (auto column : bind_data->read_columns) {
		const bool categorical = anomaly::IsCategoricalType(schema.types[column]);
		bind_data->column_names.push_back(schema.names[column]);
		bind_data->is_categorical.push_back(categorical);
		has_categorical = has_categorical || categorical;
	}
	if (parameters.HasWeightColumn()) {
		bind_data->read_columns.push_back(anomaly::ResolveFeatureColumns(function_name, "input_table", schema,
		                                                                 {parameters.weight_column}, false)[0]);
		bind_data->is_categorical.push_back(false);
	}
	// FitMixed/ScoreBatchMixed are required for categorical columns and all advanced
	// parameters: weights, Extended IF (ndim), scoring metrics and SCiForest (ntry, gain)
	bind_data->use_mixed_path = has_categorical || parameters.HasWeightColumn() || parameters.ndim > 1 ||
	                            parameters.scoring_metric != ScoringMetric::Depth || parameters.ntry > 1 ||
	                            parameters.prob_pick_avg_gain > 0.0;

	DefineIsolationForestSchema(parameters.output_mode, is_multivariate, return_types, names);
	bind_data->id_column =
	    BindIdColumnFromSchema(input, function_name, schema.names, schema.types, parameters.output_mode == "scores",
	                           "scores", bind_data->id_col_idx);
	InsertIdColumn(bind_data->id_column, function_name, return_types, names);
	return bind_data;
}

// The table-name functions call these too, so each call is recorded once
static unique_ptr<FunctionData> IsolationForestQueryBind(ClientContext &, TableFunctionBindInput &input,
                                                         vector<LogicalType> &return_types,
                                                         duckdb_compat::BindNames &names) {
	PostHogTelemetry::Instance().RecordFunctionCall("isolation_forest");
	return BindIsolationForestQuery(input, "isolation_forest_query", false, return_types, names);
}

static unique_ptr<FunctionData> IsolationForestMultivariateQueryBind(ClientContext &, TableFunctionBindInput &input,
                                                                     vector<LogicalType> &return_types,
                                                                     duckdb_compat::BindNames &names) {
	PostHogTelemetry::Instance().RecordFunctionCall("isolation_forest_mv");
	return BindIsolationForestQuery(input, "isolation_forest_mv_query", true, return_types, names);
}

// Collect one input chunk. Every row is counted, so row_id is the 1-based position in the
// input (the table row number), also after rows skipped because a value is NULL or NaN.
static OperatorResultType IsolationForestCollect(ExecutionContext &exec, TableFunctionInput &data_p, DataChunk &input,
                                                 DataChunk &output) {
	auto &bind_data = data_p.bind_data->Cast<IsolationForestBindData>();
	auto &state = data_p.global_state->Cast<IsolationForestGlobalState>();
	ThrowIfInterrupted(exec.client);
	std::lock_guard<std::mutex> guard(state.lock);
	anomaly::RejectRowsAfterFit(bind_data.function_name, state.computed, input);

	const idx_t n_features = bind_data.column_names.size();
	const bool has_weights = bind_data.parameters.HasWeightColumn();
	const bool keep_rows = bind_data.parameters.output_mode == "scores";
	auto &reader = *state.reader;
	reader.Load(input);
	idx_t n_scored = 0;
	for (idx_t row = 0; row < input.size(); ++row) {
		state.source_row++;
		if (reader.HasNull(row)) {
			continue;
		}

		// Checked before rows with a NaN or +-Inf feature are left out of the fit, so an
		// invalid weight is an error in any scored or skipped row
		double weight = 0.0;
		if (has_weights) {
			weight = reader.Number(n_features, row);
			if (weight < 0.0) {
				throw InvalidInputException("sample_weights cannot contain negative values");
			}
			if (!std::isfinite(weight)) {
				throw InvalidInputException("sample_weights must contain finite non-negative values");
			}
		}

		auto kind = IsolationRowKind::FINITE;
		for (idx_t col = 0; col < n_features && kind != IsolationRowKind::SKIPPED_NAN; ++col) {
			if (bind_data.is_categorical[col]) {
				continue;
			}
			const double value = reader.Number(col, row);
			if (std::isnan(value)) {
				kind = IsolationRowKind::SKIPPED_NAN;
			} else if (std::isinf(value)) {
				kind = IsolationRowKind::NON_FINITE_ANOMALY;
			}
		}
		if (kind == IsolationRowKind::SKIPPED_NAN) {
			continue;
		}

		state.scored_rows.set_index(n_scored++, row);
		if (keep_rows) {
			state.source_row_ids.push_back(state.source_row);
			if (!bind_data.is_multivariate) {
				state.first_column_values.push_back(reader.Number(0, row));
			}
		}
		state.non_finite_rows.push_back(kind == IsolationRowKind::NON_FINITE_ANOMALY);
		// +-Inf rows are anomalies by definition and stay out of the trees
		if (kind == IsolationRowKind::NON_FINITE_ANOMALY) {
			continue;
		}

		state.n_finite++;
		if (!bind_data.is_multivariate) {
			state.finite_sum += reader.Number(0, row);
		}
		for (idx_t col = 0; col < n_features; ++col) {
			if (!bind_data.use_mixed_path) {
				state.flat_data.push_back(reader.Number(col, row));
			} else if (bind_data.is_categorical[col]) {
				state.column_data[col].category_indices.push_back(
				    state.column_info[col].AddCategory(reader.Text(col, row)));
			} else {
				state.column_data[col].numeric_values.push_back(reader.Number(col, row));
			}
		}
		if (has_weights) {
			state.sample_weights.push_back(weight);
		}
	}
	if (state.ids) {
		// The id is never a filter: NULL ids are passed through
		state.ids->Append(input.data[bind_data.id_col_idx], state.scored_rows, n_scored);
	}

	duckdb_compat::SetChildCardinality(output, 0);
	return OperatorResultType::NEED_MORE_INPUT;
}

// Fit the forest on the collected rows and score them
static void ComputeIsolationForest(ClientContext &context, const IsolationForestBindData &bind_data,
                                   IsolationForestGlobalState &state) {
	const bool univariate = !bind_data.is_multivariate;
	if (state.n_finite == 0) {
		FinishIsolationForestScores(state, nullptr, {}, state.non_finite_rows, 0.0, univariate);
		return;
	}

	auto &parameters = bind_data.parameters;
	const uint64_t seed =
	    parameters.has_seed
	        ? parameters.seed
	        : static_cast<uint64_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count());
	IsolationForest forest(parameters.n_trees, parameters.sample_size, parameters.contamination, seed, parameters.ndim,
	                       parameters.coef_type, parameters.scoring_metric, parameters.ntry,
	                       parameters.prob_pick_avg_gain);
	forest.SetInterruptCheck([&context]() { ThrowIfInterrupted(context); });
	forest.SetMaxThreads(anomaly::ModelThreads(context));

	std::vector<double> finite_scores;
	if (bind_data.use_mixed_path) {
		forest.FitMixed(state.column_data, state.column_info, state.sample_weights);
		finite_scores = forest.ScoreBatchMixed(state.column_data);
	} else {
		const size_t n_features = bind_data.column_names.size();
		forest.FitFlat(state.flat_data, state.n_finite, n_features);
		finite_scores = forest.ScoreBatchFlat(state.flat_data, state.n_finite, n_features);
	}
	FinishIsolationForestScores(state, &forest, finite_scores, state.non_finite_rows, state.finite_sum, univariate);
	// The input is not needed to emit the result
	std::vector<double>().swap(state.flat_data);
	std::vector<ColumnData>().swap(state.column_data);
	std::vector<double>().swap(state.sample_weights);
}

static OperatorFinalizeResultType IsolationForestFinalize(ExecutionContext &exec, TableFunctionInput &data_p,
                                                          DataChunk &output) {
	auto &bind_data = data_p.bind_data->Cast<IsolationForestBindData>();
	auto &state = data_p.global_state->Cast<IsolationForestGlobalState>();
	auto &parameters = bind_data.parameters;
	std::lock_guard<std::mutex> guard(state.lock);
	if (!state.computed) {
		state.computed = true;
		ComputeIsolationForest(exec.client, bind_data, state);
	}

	// Output results, streamed chunk-wise from the scores held in the state
	if (parameters.output_mode == "scores") {
		// Scores mode - return individual rows
		const idx_t remaining = state.scores.size() - state.current_row;
		if (remaining == 0) {
			duckdb_compat::SetChildCardinality(output, 0);
			return OperatorFinalizeResultType::FINISHED;
		}
		// The ids are in scan order like the scores; their chunks set the size of the output
		const idx_t count = state.ids ? state.ids->NextChunk() : MinValue<idx_t>(remaining, STANDARD_VECTOR_SIZE);
		if (count == 0 || count > remaining) {
			throw InternalException("%s: the id column does not match the scored rows", bind_data.function_name);
		}
		duckdb_compat::SetChildCardinality(output, count);

		auto row_ids = duckdb_compat::FlatData<int64_t>(output.data[0]);
		idx_t col = 1;
		if (state.ids) {
			state.ids->CopyChunk(output.data[col++]);
		}
		double *values = nullptr;
		if (!bind_data.is_multivariate) {
			values = duckdb_compat::FlatData<double>(output.data[col++]);
		}
		auto anomaly_scores = duckdb_compat::FlatData<double>(output.data[col++]);
		auto is_anomaly = duckdb_compat::FlatData<bool>(output.data[col]);

		for (idx_t i = 0; i < count; ++i) {
			idx_t r = state.current_row + i;
			row_ids[i] = state.source_row_ids[r];
			if (values) {
				values[i] = state.first_column_values[r];
			}
			anomaly_scores[i] = state.scores[r];
			is_anomaly[i] = state.anomaly_flags[r];
		}
		state.current_row += count;
		return state.current_row < state.scores.size() ? OperatorFinalizeResultType::HAVE_MORE_OUTPUT
		                                               : OperatorFinalizeResultType::FINISHED;
	}

	// Summary mode - return single row, also for an empty input
	if (state.current_row > 0) {
		duckdb_compat::SetChildCardinality(output, 0);
		return OperatorFinalizeResultType::FINISHED;
	}
	state.current_row = 1;
	string status = state.outlier_count > 0 ? "fail" : "pass";
	string message = state.outlier_count == 0 ? "No anomalies detected"
	                                          : std::to_string(state.outlier_count) + " anomalies detected";
	output.data[0].SetValue(0, Value(status));
	output.data[1].SetValue(0, Value::BIGINT(state.outlier_count));
	output.data[2].SetValue(0, Value::BIGINT(state.total_count));
	if (bind_data.is_multivariate) {
		output.data[3].SetValue(0, Value::INTEGER(static_cast<int32_t>(bind_data.column_names.size())));
	} else {
		output.data[3].SetValue(0, state.avg_is_null ? Value(LogicalType(LogicalTypeId::DOUBLE))
		                                             : Value::DOUBLE(state.avg_value));
	}
	output.data[4].SetValue(0, Value::DOUBLE(parameters.contamination));
	output.data[5].SetValue(0, Value::INTEGER(static_cast<int32_t>(parameters.n_trees)));
	output.data[6].SetValue(0, Value(message));
	duckdb_compat::SetChildCardinality(output, 1);
	return OperatorFinalizeResultType::FINISHED;
}

//===--------------------------------------------------------------------===//
// DBSCAN Table Function - Actual C++ Execution
//===--------------------------------------------------------------------===//

// The parameters of a DBSCAN call, validated
struct DBSCANParameters {
	double eps = 0.5;
	int64_t min_pts = 5;
	string output_mode; // "summary" or "clusters"
	DistanceMetric metric = DistanceMetric::EUCLIDEAN;
};

// Bind data for dbscan_query and dbscan_mv_query (immutable after bind)
struct DBSCANBindData : public TableFunctionData {
	string function_name;
	bool is_multivariate = false;
	DBSCANParameters parameters;
	vector<idx_t> feature_columns; // Input columns to cluster
	IdColumn id_column;            // Optional pass-through identifier ('clusters' mode)
	idx_t id_col_idx = DConstants::INVALID_INDEX;
};

// Global state for DBSCAN execution: the collected input, then the clustering
struct DBSCANGlobalState : public GlobalTableFunctionState {
	std::mutex lock;       // Pipelines of one input (UNION ALL) can overlap
	bool computed = false;
	idx_t current_row = 0;

	// Collected input
	unique_ptr<anomaly::FeatureReader> reader;
	SelectionVector kept_rows;
	int64_t source_row = 0;
	std::vector<double> flat_data; // row-major: one value per feature and point

	// Per point, in scan order; filled in 'clusters' mode only
	std::vector<int64_t> source_row_ids;     // 1-based scan position ("row_id")
	unique_ptr<IdColumnBuffer> ids;          // id_column values (nullptr without id_column)
	std::vector<double> first_column_values; // univariate only ("value" output column)

	// Clustering
	std::vector<DBSCANPoint> points;
	std::vector<double> anomaly_scores;
	int64_t total_count = 0;
	int64_t cluster_count = 0;
	int64_t noise_count = 0;
	int64_t largest_cluster_size = 0;
};

// Initialize global state
static unique_ptr<GlobalTableFunctionState> DBSCANInit(ClientContext &context, TableFunctionInitInput &input) {
	auto &bind_data = input.bind_data->Cast<DBSCANBindData>();
	auto state = make_uniq<DBSCANGlobalState>();
	state->reader = make_uniq<anomaly::FeatureReader>(context, bind_data.feature_columns,
	                                                  std::vector<bool>(bind_data.feature_columns.size(), false));
	state->kept_rows.Initialize(STANDARD_VECTOR_SIZE);
	if (bind_data.id_column.Enabled()) {
		state->ids = make_uniq<IdColumnBuffer>(context, bind_data.id_column.type);
	}
	return state;
}

static const char *DistanceMetricToString(DistanceMetric metric) {
	switch (metric) {
	case DistanceMetric::MANHATTAN:
		return "manhattan";
	case DistanceMetric::CHEBYSHEV:
		return "chebyshev";
	default:
		return "euclidean";
	}
}

// Parameters of both DBSCAN functions, positional (from index 2 on) or named, with their
// defaults for an absent or NULL value; metric is always named
static DBSCANParameters ParseDBSCANParameters(const TableFunctionBindInput &input, const string &function_name) {
	DBSCANParameters result;
	result.eps = OptionOr<double>(input, 2, "eps", 0.5);
	result.min_pts = OptionOr<int64_t>(input, 3, "min_pts", 5);
	const string output_mode = OptionOr<string>(input, 4, "output_mode", "summary");
	const string metric = LowerOption(OptionOr<string>(input, anomaly::NAMED_ONLY, "metric", "euclidean"));

	if (!std::isfinite(result.eps) || result.eps <= 0.0) {
		throw BinderException(function_name + ": eps must be a finite number > 0.0");
	}
	if (result.min_pts < 1) {
		throw BinderException(function_name + ": min_pts must be >= 1");
	}
	result.output_mode = NormalizeAnomalyOutputMode(output_mode, "clusters", function_name);
	if (metric == "manhattan") {
		result.metric = DistanceMetric::MANHATTAN;
	} else if (metric == "chebyshev") {
		result.metric = DistanceMetric::CHEBYSHEV;
	} else if (metric != "euclidean") {
		throw BinderException("%s: metric must be 'euclidean', 'manhattan', or 'chebyshev'", function_name);
	}
	return result;
}

// Shared output schema for both DBSCAN functions
static void DefineDBSCANSchema(const string &output_mode, bool include_value, bool include_n_columns,
                               vector<LogicalType> &return_types, duckdb_compat::BindNames &names) {
	if (output_mode == "clusters") {
		// Per-row output: one row per non-NULL input row
		names.emplace_back("row_id");
		return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
		if (include_value) {
			names.emplace_back("value");
			return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
		}
		names.emplace_back("cluster_id");
		return_types.emplace_back(LogicalType(LogicalTypeId::INTEGER));
		names.emplace_back("point_type");
		return_types.emplace_back(LogicalType(LogicalTypeId::VARCHAR));
		names.emplace_back("neighbor_count");
		return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
		names.emplace_back("anomaly_score");
		return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
		names.emplace_back("is_anomaly");
		return_types.emplace_back(LogicalType(LogicalTypeId::BOOLEAN));
	} else {
		// Summary output: a single row with aggregate clustering statistics
		names.emplace_back("status");
		return_types.emplace_back(LogicalType(LogicalTypeId::VARCHAR));
		names.emplace_back("cluster_count");
		return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
		names.emplace_back("noise_count");
		return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
		names.emplace_back("total_count");
		return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
		names.emplace_back("noise_rate");
		return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
		names.emplace_back("largest_cluster_size");
		return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
		names.emplace_back("eps");
		return_types.emplace_back(LogicalType(LogicalTypeId::DOUBLE));
		names.emplace_back("min_pts");
		return_types.emplace_back(LogicalType(LogicalTypeId::BIGINT));
		if (include_n_columns) {
			names.emplace_back("n_columns");
			return_types.emplace_back(LogicalType(LogicalTypeId::INTEGER));
		}
		names.emplace_back("message");
		return_types.emplace_back(LogicalType(LogicalTypeId::VARCHAR));
	}
}

// dbscan and dbscan_mv: validate the call against the table, then run the *_query function on it
static unique_ptr<TableRef> ReplaceDBSCAN(ClientContext &context, TableFunctionBindInput &input,
                                          const string &function_name, bool is_multivariate) {
	const string table_name = RequireNonNullArgument(input, 0, function_name, "table_name");
	const auto requested = RequestedFeatureColumns(input, function_name, is_multivariate);
	const auto parameters = ParseDBSCANParameters(input, function_name);

	const auto schema = InputSchema::FromTable(context, function_name, table_name);
	vector<string> features;
	for (auto column : anomaly::ResolveFeatureColumns(function_name, table_name, schema, requested, false)) {
		features.push_back(schema.names[column]);
	}
	vector<string> input_columns = features;
	vector<std::pair<string, string>> options = {
	    {"eps", anomaly::DoubleSQL(parameters.eps)},
	    {"min_pts", anomaly::BigintSQL(parameters.min_pts)},
	    {"metric", anomaly::VarcharSQL(DistanceMetricToString(parameters.metric))},
	    {"output_mode", anomaly::VarcharSQL(parameters.output_mode)}};

	const auto id_column =
	    BindIdColumn(context, input, function_name, table_name, parameters.output_mode == "clusters", "clusters");
	if (id_column.Enabled()) {
		// Reports a name that collides with an output column under this function's name
		vector<LogicalType> return_types;
		duckdb_compat::BindNames names;
		DefineDBSCANSchema(parameters.output_mode, !is_multivariate, is_multivariate, return_types, names);
		InsertIdColumn(id_column, function_name, return_types, names);
		input_columns.push_back(id_column.name);
		options.emplace_back("id_column", anomaly::VarcharSQL(id_column.name));
	}
	return anomaly::CallQueryFunction(context, function_name, table_name, input_columns,
	                                  is_multivariate ? anomaly::VarcharListSQL(features)
	                                                  : anomaly::VarcharSQL(features[0]),
	                                  options);
}

static unique_ptr<TableRef> DBSCANBindReplace(ClientContext &context, TableFunctionBindInput &input) {
	MarkStatementAlwaysRebind(input);
	return ReplaceDBSCAN(context, input, "dbscan", false);
}

static unique_ptr<TableRef> DBSCANMultivariateBindReplace(ClientContext &context, TableFunctionBindInput &input) {
	MarkStatementAlwaysRebind(input);
	return ReplaceDBSCAN(context, input, "dbscan_mv", true);
}

static unique_ptr<FunctionData> BindDBSCANQuery(TableFunctionBindInput &input, const string &function_name,
                                                bool is_multivariate, vector<LogicalType> &return_types,
                                                duckdb_compat::BindNames &names) {
	auto bind_data = make_uniq<DBSCANBindData>();
	bind_data->function_name = function_name;
	bind_data->is_multivariate = is_multivariate;
	const auto requested = RequestedFeatureColumns(input, function_name, is_multivariate);
	bind_data->parameters = ParseDBSCANParameters(input, function_name);

	const auto schema = InputSchema::FromQuery(input);
	bind_data->feature_columns =
	    anomaly::ResolveFeatureColumns(function_name, "input_table", schema, requested, false);

	const string &output_mode = bind_data->parameters.output_mode;
	DefineDBSCANSchema(output_mode, !is_multivariate, is_multivariate, return_types, names);
	bind_data->id_column = BindIdColumnFromSchema(input, function_name, schema.names, schema.types,
	                                              output_mode == "clusters", "clusters", bind_data->id_col_idx);
	InsertIdColumn(bind_data->id_column, function_name, return_types, names);
	return bind_data;
}

// The table-name functions call these too, so each call is recorded once
static unique_ptr<FunctionData> DBSCANQueryBind(ClientContext &, TableFunctionBindInput &input,
                                                vector<LogicalType> &return_types, duckdb_compat::BindNames &names) {
	PostHogTelemetry::Instance().RecordFunctionCall("metric_dbscan");
	return BindDBSCANQuery(input, "dbscan_query", false, return_types, names);
}

static unique_ptr<FunctionData> DBSCANMultivariateQueryBind(ClientContext &, TableFunctionBindInput &input,
                                                            vector<LogicalType> &return_types,
                                                            duckdb_compat::BindNames &names) {
	PostHogTelemetry::Instance().RecordFunctionCall("metric_dbscan_mv");
	return BindDBSCANQuery(input, "dbscan_mv_query", true, return_types, names);
}

static const char *DBSCANPointTypeToString(PointType type) {
	switch (type) {
	case PointType::CORE:
		return "CORE";
	case PointType::BORDER:
		return "BORDER";
	case PointType::NOISE:
		return "NOISE";
	default:
		return "UNVISITED";
	}
}

// Collect one input chunk. Every row is counted, so row_id is the 1-based position in the
// input (the table row number), also after rows skipped because a value is NULL.
static OperatorResultType DBSCANCollect(ExecutionContext &exec, TableFunctionInput &data_p, DataChunk &input,
                                        DataChunk &output) {
	auto &bind_data = data_p.bind_data->Cast<DBSCANBindData>();
	auto &state = data_p.global_state->Cast<DBSCANGlobalState>();
	ThrowIfInterrupted(exec.client);
	std::lock_guard<std::mutex> guard(state.lock);
	anomaly::RejectRowsAfterFit(bind_data.function_name, state.computed, input);

	const idx_t n_features = bind_data.feature_columns.size();
	const bool keep_rows = bind_data.parameters.output_mode == "clusters";
	auto &reader = *state.reader;
	reader.Load(input);
	idx_t n_kept = 0;
	for (idx_t row = 0; row < input.size(); ++row) {
		state.source_row++;
		if (reader.HasNull(row)) {
			continue;
		}
		state.kept_rows.set_index(n_kept++, row);
		if (keep_rows) {
			state.source_row_ids.push_back(state.source_row);
		}
		for (idx_t col = 0; col < n_features; ++col) {
			state.flat_data.push_back(reader.Number(col, row));
		}
	}
	state.total_count += static_cast<int64_t>(n_kept);
	if (state.ids) {
		// The id is never a filter: NULL ids are passed through
		state.ids->Append(input.data[bind_data.id_col_idx], state.kept_rows, n_kept);
	}

	duckdb_compat::SetChildCardinality(output, 0);
	return OperatorResultType::NEED_MORE_INPUT;
}

// Cluster the collected points
static void ComputeDBSCAN(ClientContext &context, const DBSCANBindData &bind_data, DBSCANGlobalState &state) {
	auto &parameters = bind_data.parameters;
	const bool keep_rows = parameters.output_mode == "clusters";
	if (state.total_count > 0) {
		DBSCAN dbscan(parameters.eps, static_cast<size_t>(parameters.min_pts), parameters.metric);
		dbscan.SetInterruptCheck([&context]() { ThrowIfInterrupted(context); });
		dbscan.SetMaxThreads(anomaly::ModelThreads(context));
		dbscan.FitFlat(state.flat_data, static_cast<size_t>(state.total_count), bind_data.feature_columns.size());

		state.cluster_count = static_cast<int64_t>(dbscan.GetClusterCount());
		state.noise_count = static_cast<int64_t>(dbscan.GetNoiseCount());
		state.largest_cluster_size = static_cast<int64_t>(dbscan.GetLargestClusterSize());
		if (keep_rows) {
			state.points = dbscan.GetResults();
			state.anomaly_scores = dbscan.ComputeAnomalyScores();
		}
	}
	if (keep_rows && !bind_data.is_multivariate) {
		// One feature: the matrix is the "value" output column
		state.first_column_values = std::move(state.flat_data);
	}
	// The input is not needed to emit the result
	std::vector<double>().swap(state.flat_data);

	AnofoxTrace(AnofoxLogLevel::Debug, "metric: " + bind_data.function_name +
	                                       " rows=" + std::to_string(state.total_count) +
	                                       " clusters=" + std::to_string(state.cluster_count) +
	                                       " noise=" + std::to_string(state.noise_count));
}

static OperatorFinalizeResultType DBSCANFinalize(ExecutionContext &exec, TableFunctionInput &data_p,
                                                 DataChunk &output) {
	auto &bind_data = data_p.bind_data->Cast<DBSCANBindData>();
	auto &state = data_p.global_state->Cast<DBSCANGlobalState>();
	auto &parameters = bind_data.parameters;
	std::lock_guard<std::mutex> guard(state.lock);
	if (!state.computed) {
		state.computed = true;
		ComputeDBSCAN(exec.client, bind_data, state);
	}

	// Output results, streamed chunk-wise from the clustering results
	if (parameters.output_mode == "clusters") {
		// Clusters mode - return one row per input point
		const idx_t remaining = state.points.size() - state.current_row;
		if (remaining == 0) {
			duckdb_compat::SetChildCardinality(output, 0);
			return OperatorFinalizeResultType::FINISHED;
		}
		// The ids are in scan order like the points; their chunks set the size of the output
		const idx_t count = state.ids ? state.ids->NextChunk() : MinValue<idx_t>(remaining, STANDARD_VECTOR_SIZE);
		if (count == 0 || count > remaining) {
			throw InternalException("%s: the id column does not match the clustered rows", bind_data.function_name);
		}
		duckdb_compat::SetChildCardinality(output, count);

		idx_t col = 0;
		auto row_ids = duckdb_compat::FlatData<int64_t>(output.data[col++]);
		if (state.ids) {
			state.ids->CopyChunk(output.data[col++]);
		}
		double *values = nullptr;
		if (!bind_data.is_multivariate) {
			values = duckdb_compat::FlatData<double>(output.data[col++]);
		}
		auto cluster_ids = duckdb_compat::FlatData<int32_t>(output.data[col++]);
		auto &point_type_vec = output.data[col];
		auto point_types = duckdb_compat::FlatData<string_t>(output.data[col++]);
		auto neighbor_counts = duckdb_compat::FlatData<int64_t>(output.data[col++]);
		auto anomaly_scores = duckdb_compat::FlatData<double>(output.data[col++]);
		auto is_anomaly = duckdb_compat::FlatData<bool>(output.data[col]);

		for (idx_t i = 0; i < count; ++i) {
			idx_t r = state.current_row + i;
			auto &pt = state.points[r];
			row_ids[i] = state.source_row_ids[r];
			if (values) {
				values[i] = state.first_column_values[r];
			}
			cluster_ids[i] = pt.cluster_id;
			point_types[i] = StringVector::AddString(point_type_vec, DBSCANPointTypeToString(pt.point_type));
			neighbor_counts[i] = static_cast<int64_t>(pt.neighbor_count);
			anomaly_scores[i] = state.anomaly_scores[r];
			is_anomaly[i] = pt.cluster_id == -1;
		}
		state.current_row += count;
		return state.current_row < state.points.size() ? OperatorFinalizeResultType::HAVE_MORE_OUTPUT
		                                               : OperatorFinalizeResultType::FINISHED;
	}

	// Summary mode - return single row, also for an empty input
	if (state.current_row > 0) {
		duckdb_compat::SetChildCardinality(output, 0);
		return OperatorFinalizeResultType::FINISHED;
	}
	state.current_row = 1;
	string status = state.noise_count > 0 ? "fail" : "pass";
	string message = state.noise_count == 0 ? "No noise points detected"
	                                        : std::to_string(state.noise_count) + " noise point(s) detected";
	double noise_rate = state.total_count > 0
	                        ? static_cast<double>(state.noise_count) / static_cast<double>(state.total_count)
	                        : 0.0;

	idx_t col = 0;
	output.data[col++].SetValue(0, Value(status));
	output.data[col++].SetValue(0, Value::BIGINT(state.cluster_count));
	output.data[col++].SetValue(0, Value::BIGINT(state.noise_count));
	output.data[col++].SetValue(0, Value::BIGINT(state.total_count));
	output.data[col++].SetValue(0, Value::DOUBLE(noise_rate));
	output.data[col++].SetValue(0, Value::BIGINT(state.largest_cluster_size));
	output.data[col++].SetValue(0, Value::DOUBLE(parameters.eps));
	output.data[col++].SetValue(0, Value::BIGINT(parameters.min_pts));
	if (bind_data.is_multivariate) {
		output.data[col++].SetValue(0, Value::INTEGER(static_cast<int32_t>(bind_data.feature_columns.size())));
	}
	output.data[col++].SetValue(0, Value(message));
	duckdb_compat::SetChildCardinality(output, 1);
	return OperatorFinalizeResultType::FINISHED;
}

//===--------------------------------------------------------------------===//
// Registration
//===--------------------------------------------------------------------===//

static FunctionDescription AnomalyDescription(const string &text, const string &example) {
	FunctionDescription description;
	description.description = text;
	description.examples = {example};
	description.categories = {"metric", "anomaly-detection"};
	return description;
}

// isolation_forest, isolation_forest_mv, dbscan and dbscan_mv, each with its *_query function.
// All parameters after the columns are optional; defaults are applied at bind time.
static void RegisterAnomalyFunctions(ExtensionLoader &loader) {
	using anomaly::Parameter;
	const LogicalType varchar(LogicalTypeId::VARCHAR);
	const LogicalType bigint(LogicalTypeId::BIGINT);
	const LogicalType dbl(LogicalTypeId::DOUBLE);
	const Parameter table_name {"table_name", varchar};
	const Parameter column_name {"column_name", varchar};
	// A comma-separated VARCHAR or a LIST(VARCHAR)
	const Parameter column_names {"column_names", LogicalType(LogicalTypeId::ANY)};

	const auto table_parameters = [&](const Parameter &columns, const vector<Parameter> &options) {
		vector<Parameter> parameters = {table_name, columns};
		parameters.insert(parameters.end(), options.begin(), options.end());
		return parameters;
	};

	// anofox_tab_isolation_forest(table_name, column_name, n_trees=100, sample_size=256, contamination=0.1,
	//                             output_mode='summary', seed=NULL)
	const vector<Parameter> forest_options = {{"n_trees", bigint},
	                                          {"sample_size", bigint},
	                                          {"contamination", dbl},
	                                          {"output_mode", varchar},
	                                          {"seed", bigint}};
	anomaly::RegisterTableNameFunction(
	    loader, "isolation_forest", table_parameters(column_name, forest_options), 2, {},
	    DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, IsolationForestBindReplace),
	    AnomalyDescription("Detects univariate outliers in a numeric column using the Isolation Forest algorithm. "
	                       "Returns scores and outlier labels.",
	                       "SELECT * FROM isolation_forest('sales', 'amount', 100, 256, 0.05, 'scores');"));
	anomaly::RegisterQueryFunction(
	    loader, "isolation_forest", column_name, forest_options,
	    DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, IsolationForestQueryBind),
	    DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, IsolationForestInit),
	    DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, IsolationForestCollect),
	    DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, IsolationForestFinalize),
	    AnomalyDescription("Detects univariate outliers in a numeric column of a query result using the Isolation "
	                       "Forest algorithm.",
	                       "SELECT * FROM isolation_forest_query((SELECT * FROM sales), 'amount', output_mode := "
	                       "'scores');"));

	// anofox_tab_isolation_forest_mv(table_name, column_names, <as above>, ndim=1, coef_type='uniform',
	//                                scoring_metric='depth', weight_column=NULL, ntry=1, prob_pick_avg_gain=0.0)
	vector<Parameter> forest_mv_options = forest_options;
	forest_mv_options.push_back({"ndim", bigint});
	forest_mv_options.push_back({"coef_type", varchar});
	forest_mv_options.push_back({"scoring_metric", varchar});
	forest_mv_options.push_back({"weight_column", varchar});
	forest_mv_options.push_back({"ntry", bigint});
	forest_mv_options.push_back({"prob_pick_avg_gain", dbl});
	anomaly::RegisterTableNameFunction(
	    loader, "isolation_forest_mv", table_parameters(column_names, forest_mv_options), 2, {},
	    DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, IsolationForestMultivariateBindReplace),
	    AnomalyDescription("Detects multivariate outliers across multiple columns (comma-separated or a list) using the "
	                       "Isolation Forest algorithm.",
	                       "SELECT * FROM isolation_forest_mv('sales', 'amount,qty', 100, 256, 0.05, 'scores');"));
	anomaly::RegisterQueryFunction(
	    loader, "isolation_forest_mv", column_names, forest_mv_options,
	    DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, IsolationForestMultivariateQueryBind),
	    DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, IsolationForestInit),
	    DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, IsolationForestCollect),
	    DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, IsolationForestFinalize),
	    AnomalyDescription("Detects multivariate outliers across multiple columns of a query result using the "
	                       "Isolation Forest algorithm.",
	                       "SELECT * FROM isolation_forest_mv_query((SELECT * FROM sales), ['amount', 'qty'], "
	                       "output_mode := 'scores');"));

	// anofox_tab_dbscan(table_name, column_name, eps=0.5, min_pts=5, output_mode='summary', metric := 'euclidean')
	const vector<Parameter> dbscan_options = {{"eps", dbl}, {"min_pts", bigint}, {"output_mode", varchar}};
	const Parameter metric {"metric", varchar};
	vector<Parameter> dbscan_query_options = dbscan_options;
	dbscan_query_options.push_back(metric);
	anomaly::RegisterTableNameFunction(
	    loader, "dbscan", table_parameters(column_name, dbscan_options), 2, {metric},
	    DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, DBSCANBindReplace),
	    AnomalyDescription("Clusters rows by a numeric column using DBSCAN. Returns cluster labels and noise flags.",
	                       "SELECT * FROM dbscan('orders', 'amount', 0.5, 5, 'clusters');"));
	anomaly::RegisterQueryFunction(
	    loader, "dbscan", column_name, dbscan_query_options, DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, DBSCANQueryBind),
	    DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, DBSCANInit), DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, DBSCANCollect),
	    DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, DBSCANFinalize),
	    AnomalyDescription("Clusters the rows of a query result by a numeric column using DBSCAN.",
	                       "SELECT * FROM dbscan_query((SELECT * FROM orders), 'amount', eps := 0.5, output_mode := "
	                       "'clusters');"));

	// anofox_tab_dbscan_mv(table_name, column_names, <as above>)
	anomaly::RegisterTableNameFunction(
	    loader, "dbscan_mv", table_parameters(column_names, dbscan_options), 2, {metric},
	    DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, DBSCANMultivariateBindReplace),
	    AnomalyDescription("Clusters rows by multiple numeric columns (comma-separated or a list) using DBSCAN. Returns "
	                       "cluster labels and noise flags.",
	                       "SELECT * FROM dbscan_mv('orders', 'amount,qty', 0.5, 5, 'clusters');"));
	anomaly::RegisterQueryFunction(
	    loader, "dbscan_mv", column_names, dbscan_query_options,
	    DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, DBSCANMultivariateQueryBind),
	    DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, DBSCANInit), DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, DBSCANCollect),
	    DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, DBSCANFinalize),
	    AnomalyDescription("Clusters the rows of a query result by multiple numeric columns using DBSCAN.",
	                       "SELECT * FROM dbscan_mv_query((SELECT * FROM orders), ['amount', 'qty'], eps := 0.5, "
	                       "output_mode := 'clusters');"));
}

void RegisterMetricFunctions(ExtensionLoader &loader) {
	// Register metric table functions using bind_replace pattern
	// This generates SQL queries dynamically for stateless data quality validation

	// anofox_tab_volume(table_name, min_rows, max_rows) (alias: volume)
	TableFunction volume_func("anofox_tab_volume",
	                           {LogicalType(LogicalTypeId::VARCHAR), LogicalType(LogicalTypeId::BIGINT), LogicalType(LogicalTypeId::BIGINT)},
	                           nullptr, nullptr);
	volume_func.bind_replace = DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, MetricVolumeBindReplace);
	{
		FunctionDescription desc;
		desc.description = "Asserts that a table has between min_rows and max_rows rows, returning the count and assertion status.";
		desc.parameter_names = {"table_name", "min_rows", "max_rows"};
		desc.parameter_types = {LogicalType::VARCHAR, LogicalType::BIGINT, LogicalType::BIGINT};
		desc.examples = {"SELECT * FROM volume('orders', 100, 1000000);"};
		desc.categories = {"metric", "data-quality"};
		RegisterTableFunctionWithAlias(loader, volume_func, "volume", {std::move(desc)});
	}

	// anofox_tab_null_rate(table_name, column_name, max_null_rate) (alias: null_rate)
	TableFunction null_rate_func("anofox_tab_null_rate",
	                              {LogicalType(LogicalTypeId::VARCHAR), LogicalType(LogicalTypeId::VARCHAR), LogicalType(LogicalTypeId::DOUBLE)},
	                              nullptr, nullptr);
	null_rate_func.bind_replace = DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, MetricNullRateBindReplace);
	{
		FunctionDescription desc;
		desc.description = "Asserts that the fraction of NULL values in a column does not exceed max_null_rate.";
		desc.parameter_names = {"table_name", "column_name", "max_null_rate"};
		desc.parameter_types = {LogicalType::VARCHAR, LogicalType::VARCHAR, LogicalType::DOUBLE};
		desc.examples = {"SELECT * FROM null_rate('orders', 'email', 0.05);"};
		desc.categories = {"metric", "data-quality"};
		RegisterTableFunctionWithAlias(loader, null_rate_func, "null_rate", {std::move(desc)});
	}

	// anofox_tab_distinct_count(table_name, column_name, min_distinct, max_distinct) (alias: distinct_count)
	TableFunction distinct_func("anofox_tab_distinct_count",
	                             {LogicalType(LogicalTypeId::VARCHAR), LogicalType(LogicalTypeId::VARCHAR),
	                              LogicalType(LogicalTypeId::BIGINT), LogicalType(LogicalTypeId::BIGINT)},
	                             nullptr, nullptr);
	distinct_func.bind_replace = DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, MetricDistinctCountBindReplace);
	{
		FunctionDescription desc;
		desc.description = "Asserts that the number of distinct values in a column is between min_distinct and max_distinct.";
		desc.parameter_names = {"table_name", "column_name", "min_distinct", "max_distinct"};
		desc.parameter_types = {LogicalType::VARCHAR, LogicalType::VARCHAR, LogicalType::BIGINT, LogicalType::BIGINT};
		desc.examples = {"SELECT * FROM distinct_count('orders', 'status', 1, 10);"};
		desc.categories = {"metric", "data-quality"};
		RegisterTableFunctionWithAlias(loader, distinct_func, "distinct_count", {std::move(desc)});
	}

	// anofox_tab_zscore(table_name, column_name, threshold) (alias: zscore)
	TableFunction zscore_func("anofox_tab_zscore",
	                           {LogicalType(LogicalTypeId::VARCHAR), LogicalType(LogicalTypeId::VARCHAR), LogicalType(LogicalTypeId::DOUBLE)},
	                           nullptr, nullptr);
	zscore_func.bind_replace = DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, MetricZscoreBindReplace);
	{
		FunctionDescription desc;
		desc.description = "Identifies rows where a numeric column value deviates more than threshold standard deviations from the mean.";
		desc.parameter_names = {"table_name", "column_name", "threshold"};
		desc.parameter_types = {LogicalType::VARCHAR, LogicalType::VARCHAR, LogicalType::DOUBLE};
		desc.examples = {"SELECT * FROM zscore('orders', 'amount', 3.0);"};
		desc.categories = {"metric", "data-quality"};
		RegisterTableFunctionWithAlias(loader, zscore_func, "zscore", {std::move(desc)});
	}

	// anofox_tab_iqr(table_name, column_name, iqr_multiplier) (alias: iqr)
	TableFunction iqr_func("anofox_tab_iqr",
	                        {LogicalType(LogicalTypeId::VARCHAR), LogicalType(LogicalTypeId::VARCHAR), LogicalType(LogicalTypeId::DOUBLE)},
	                        nullptr, nullptr);
	iqr_func.bind_replace = DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, MetricIQRBindReplace);
	{
		FunctionDescription desc;
		desc.description = "Identifies rows where a numeric column value is an outlier by the IQR (interquartile range) method.";
		desc.parameter_names = {"table_name", "column_name", "iqr_multiplier"};
		desc.parameter_types = {LogicalType::VARCHAR, LogicalType::VARCHAR, LogicalType::DOUBLE};
		desc.examples = {"SELECT * FROM iqr('orders', 'amount', 1.5);"};
		desc.categories = {"metric", "data-quality"};
		RegisterTableFunctionWithAlias(loader, iqr_func, "iqr", {std::move(desc)});
	}

	// anofox_tab_schema_check(table_name, required_columns) (alias: schema_check)
	TableFunction schema_func("anofox_tab_schema_check",
	                           {LogicalType(LogicalTypeId::VARCHAR), LogicalType::LIST(LogicalType(LogicalTypeId::VARCHAR))},
	                           nullptr, nullptr);
	schema_func.bind_replace = DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, MetricSchemaBindReplace);
	{
		FunctionDescription desc;
		desc.description = "Asserts that a table contains all the required column names.";
		desc.parameter_names = {"table_name", "required_columns"};
		desc.parameter_types = {LogicalType::VARCHAR, LogicalType::LIST(LogicalType::VARCHAR)};
		desc.examples = {"SELECT * FROM schema_check('orders', ['id', 'amount', 'status']);"};
		desc.categories = {"metric", "data-quality"};
		RegisterTableFunctionWithAlias(loader, schema_func, "schema_check", {std::move(desc)});
	}

	// anofox_tab_freshness(table_name, timestamp_column, max_age) or (table_name, timestamp_column, max_age, reference_time) (alias: freshness)
	TableFunctionSet freshness_set("anofox_tab_freshness");

	// Basic overload with 3 parameters
	TableFunction freshness_func_basic("anofox_tab_freshness",
	                                    {LogicalType(LogicalTypeId::VARCHAR), LogicalType(LogicalTypeId::VARCHAR), LogicalType(LogicalTypeId::INTERVAL)},
	                                    nullptr, nullptr);
	freshness_func_basic.bind_replace = DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, MetricFreshnessBindReplace);
	freshness_set.AddFunction(freshness_func_basic);

	// Full overload with 4 parameters (includes reference_time). ANY: a TIMESTAMP, an instant
	// (TIMESTAMP WITH TIME ZONE, e.g. now()), a DATE or a timestamp string; two overloads for
	// TIMESTAMP and TIMESTAMPTZ would make a string literal ambiguous
	TableFunction freshness_func_full("anofox_tab_freshness",
	                                   {LogicalType(LogicalTypeId::VARCHAR), LogicalType(LogicalTypeId::VARCHAR),
	                                    LogicalType(LogicalTypeId::INTERVAL), LogicalType(LogicalTypeId::ANY)},
	                                   nullptr, nullptr);
	freshness_func_full.bind_replace = DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, MetricFreshnessBindReplace);
	freshness_set.AddFunction(freshness_func_full);

	{
		FunctionDescription desc;
		desc.description = "Returns rows where the most recent value in a timestamp column is older than the specified maximum age interval. Optionally accepts a reference time.";
		desc.parameter_names = {"table_name", "timestamp_column", "max_age", "reference_time"};
		desc.examples = {"SELECT * FROM freshness('events', 'created_at', INTERVAL '1 day');"};
		desc.categories = {"metric", "data-quality"};
		// Same description on the alias -- see the note on the outlier_tree alias.
		RegisterTableFunctionSetWithAlias(loader, std::move(freshness_set), "freshness", {std::move(desc)});
	}

	RegisterAnomalyFunctions(loader);
}

} // namespace anofox
} // namespace duckdb
