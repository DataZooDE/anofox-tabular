#include "anofox_diff.hpp"
#include "anofox_function_alias.hpp"
#include "anofox_sql_utils.hpp"
#include "anofox_trace.hpp"
#include "telemetry.hpp"

#include "duckdb/common/string_util.hpp"
#include "duckdb/common/types/value.hpp"
#include "duckdb/function/table_function.hpp"
#include "duckdb/parser/keyword_helper.hpp"
#include "duckdb/parser/parser.hpp"
#include "duckdb/parser/tableref/subqueryref.hpp"
#include "duckdb/parser/parsed_data/create_table_function_info.hpp"
#include "duckdb/main/client_context.hpp"
#include "duckdb_compat.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include "anofox_tabular_banner.hpp"

namespace duckdb {
namespace anofox {

namespace {

//===--------------------------------------------------------------------===//
// Helper Functions
//===--------------------------------------------------------------------===//

// Marker columns used to track row presence on each side of the FULL OUTER
// JOIN. Unlike "first primary key IS NULL" checks, the markers stay correct
// when primary key values themselves are NULL.
constexpr const char *SOURCE_PRESENT_MARKER = "__anofox_diff_s_present";
constexpr const char *TARGET_PRESENT_MARKER = "__anofox_diff_t_present";
// Output columns the diff adds next to the target columns
constexpr const char *DIFF_TYPE_COLUMN = "diff_type";
constexpr const char *CHANGED_COLUMNS_COLUMN = "changed_columns";

vector<string> ParseColumnList(const Value &column_value) {
	vector<string> result;
	if (column_value.IsNull()) {
		return result;
	}

	if (column_value.type().id() == LogicalTypeId::VARCHAR) {
		// Single column name
		result.push_back(column_value.ToString());
	} else if (column_value.type().id() == LogicalTypeId::LIST) {
		// List of column names
		auto &list_children = ListValue::GetChildren(column_value);
		for (const auto &child : list_children) {
			if (!child.IsNull()) {
				result.push_back(child.ToString());
			}
		}
	}

	return result;
}

// Resolve the columns (names and types) of a table or view through the catalog of the
// calling context so schema problems surface as clear binder errors instead of confusing
// errors from the generated SQL.
vector<ResolvedColumn> GetRelationColumns(ClientContext &context, const string &function_name,
                                          const string &table_name) {
	auto relation = LookupRelation(context, table_name);
	if (!relation.found) {
		throw BinderException("%s: table or view '%s' does not exist%s", function_name, table_name,
		                      MissingRelationHint(table_name));
	}
	if (relation.columns.empty()) {
		throw BinderException("%s: unable to resolve the columns of view '%s'", function_name, table_name);
	}
	return relation.columns;
}

vector<string> ColumnNames(const vector<ResolvedColumn> &columns) {
	vector<string> names;
	for (auto &column : columns) {
		names.push_back(column.name);
	}
	return names;
}

// DuckDB matches identifiers case-insensitively, so validation does too.
std::unordered_set<string> MakeColumnSet(const vector<string> &columns) {
	std::unordered_set<string> result;
	for (const auto &col : columns) {
		result.insert(StringUtil::Lower(col));
	}
	return result;
}

void ValidatePrimaryKeys(const string &function_name, const vector<string> &primary_keys,
                         const std::unordered_set<string> &available_columns, const string &side,
                         const string &table_name) {
	for (const auto &pk : primary_keys) {
		if (available_columns.find(StringUtil::Lower(pk)) == available_columns.end()) {
			throw BinderException("%s: Primary key column '%s' not found in %s table '%s'", function_name, pk, side,
			                      table_name);
		}
	}
}

void ValidateCompareColumns(const string &function_name, const vector<string> &compare_columns,
                            const std::unordered_set<string> &available_columns, const string &side,
                            const string &table_name) {
	for (const auto &col : compare_columns) {
		if (available_columns.find(StringUtil::Lower(col)) == available_columns.end()) {
			throw BinderException("%s: Compare column '%s' not found in %s table '%s'", function_name, col, side,
			                      table_name);
		}
	}
}

// The diff output is diff_type, the key columns, the other target columns and changed_columns,
// and each side of the join carries a presence marker. A target column named diff_type or
// changed_columns (any case) would collide with the added column: an ambiguous reference or a
// silently renamed changed_columns_1. A column named like a marker would collide inside the
// join. Both are rejected at bind time with a way out (a renaming view).
void RejectReservedColumnNames(const string &function_name, const vector<ResolvedColumn> &columns,
                               const string &side, const string &table_name, bool output_side) {
	for (auto &column : columns) {
		bool reserved = StringUtil::CIEquals(column.name, SOURCE_PRESENT_MARKER) ||
		                StringUtil::CIEquals(column.name, TARGET_PRESENT_MARKER);
		if (output_side) {
			reserved = reserved || StringUtil::CIEquals(column.name, DIFF_TYPE_COLUMN) ||
			           StringUtil::CIEquals(column.name, CHANGED_COLUMNS_COLUMN);
		}
		if (!reserved) {
			continue;
		}
		AnofoxTrace(AnofoxLogLevel::Warn, function_name + ": rejecting column '" + column.name + "' of " + side +
		                                      " table '" + table_name + "' (reserved diff output name)");
		// A suggested view name from the unqualified table name
		auto view_name = table_name.substr(table_name.find_last_of('.') == string::npos ? 0
		                                                                               : table_name.find_last_of('.') + 1) +
		                 "_renamed";
		throw BinderException(
		    "%s: column '%s' of %s table '%s' has the name of a diff output column (diff_type, changed_columns); "
		    "rename it in a view and diff the views, e.g. CREATE VIEW %s AS SELECT * RENAME (%s AS %s) FROM %s",
		    function_name, column.name, side, table_name, KeywordHelper::WriteOptionallyQuoted(view_name),
		    KeywordHelper::WriteOptionallyQuoted(column.name),
		    KeywordHelper::WriteOptionallyQuoted("src_" + StringUtil::Lower(column.name)), table_name);
	}
}

bool IsUnsignedInteger(const LogicalType &type) {
	switch (type.id()) {
	case LogicalTypeId::UTINYINT:
	case LogicalTypeId::USMALLINT:
	case LogicalTypeId::UINTEGER:
	case LogicalTypeId::UBIGINT:
	case LogicalTypeId::UHUGEINT:
		return true;
	default:
		return false;
	}
}

// Whether a numeric type change only widens the type, so every source value is represented
// exactly in the target type: a DECIMAL with at least as many integer and fraction digits, or a
// wider signed or unsigned integer of the same signedness. Those changes are logged at debug
// level instead of as a warning.
bool IsLosslessNumericWidening(const LogicalType &source_type, const LogicalType &target_type) {
	if (source_type.id() == LogicalTypeId::DECIMAL && target_type.id() == LogicalTypeId::DECIMAL) {
		auto source_scale = DecimalType::GetScale(source_type);
		auto target_scale = DecimalType::GetScale(target_type);
		auto source_integer_digits = DecimalType::GetWidth(source_type) - source_scale;
		auto target_integer_digits = DecimalType::GetWidth(target_type) - target_scale;
		return target_scale >= source_scale && target_integer_digits >= source_integer_digits;
	}
	auto integer_rank = [](LogicalTypeId id) {
		switch (id) {
		case LogicalTypeId::TINYINT:
		case LogicalTypeId::UTINYINT:
			return 1;
		case LogicalTypeId::SMALLINT:
		case LogicalTypeId::USMALLINT:
			return 2;
		case LogicalTypeId::INTEGER:
		case LogicalTypeId::UINTEGER:
			return 3;
		case LogicalTypeId::BIGINT:
		case LogicalTypeId::UBIGINT:
			return 4;
		case LogicalTypeId::HUGEINT:
		case LogicalTypeId::UHUGEINT:
			return 5;
		default:
			return 0;
		}
	};
	auto source_rank = integer_rank(source_type.id());
	auto target_rank = integer_rank(target_type.id());
	return source_rank > 0 && target_rank > 0 && IsUnsignedInteger(source_type) == IsUnsignedInteger(target_type) &&
	       target_rank >= source_rank;
}

// The type of `name` (case-insensitive) in `columns`; the column was validated before
const LogicalType &ColumnType(const vector<ResolvedColumn> &columns, const string &name) {
	for (auto &column : columns) {
		if (StringUtil::CIEquals(column.name, name)) {
			return column.type;
		}
	}
	throw InternalException("diff: column '%s' was not resolved", name);
}

// How a key or compare column whose type differs between source and target is compared.
// TEXT: on the text form (CAST AS VARCHAR) when the types are not both numeric: an implicit
// cast would abort the diff on a value like 'n/a' (INTEGER -> VARCHAR) or hide a change like
// 7 -> '007'. Numeric type changes (INTEGER -> BIGINT, DECIMAL -> DOUBLE) compare by value
// (RAW): 5000.00 equals 5000.0. A TIMESTAMP WITH TIME ZONE never depends on the session
// TimeZone: against a plain TIMESTAMP both sides compare as UTC TIMESTAMPs (UTC_TIMESTAMP, the
// TIMESTAMP is read as UTC), and in the text form it is rendered as its UTC instant with a
// '+00' suffix, the text DuckDB prints for it under TimeZone UTC.
enum class ComparisonForm { RAW, TEXT, UTC_TIMESTAMP };

bool IsPlainTimestamp(const LogicalType &type) {
	switch (type.id()) {
	case LogicalTypeId::TIMESTAMP:
	case LogicalTypeId::TIMESTAMP_SEC:
	case LogicalTypeId::TIMESTAMP_MS:
	case LogicalTypeId::TIMESTAMP_NS:
		return true;
	default:
		return false;
	}
}

ComparisonForm ChooseComparisonForm(const LogicalType &source_type, const LogicalType &target_type) {
	if (source_type == target_type || (source_type.IsNumeric() && target_type.IsNumeric())) {
		return ComparisonForm::RAW;
	}
	bool source_tz = source_type.id() == LogicalTypeId::TIMESTAMP_TZ;
	bool target_tz = target_type.id() == LogicalTypeId::TIMESTAMP_TZ;
	if ((source_tz && IsPlainTimestamp(target_type)) || (target_tz && IsPlainTimestamp(source_type))) {
		return ComparisonForm::UTC_TIMESTAMP;
	}
	return ComparisonForm::TEXT;
}

// A retyped key or compare column: how it is compared and its type on each side.
struct RetypedColumn {
	ComparisonForm form;
	LogicalType source_type;
	LogicalType target_type;
};

// The resolved column plan of a diff: the effective compare set, the retyped key and
// compare columns (by lower-case name), the type of each compare column on both sides and how
// numeric compare columns are compared.
struct DiffColumnPlan {
	vector<string> compare_columns;
	std::unordered_map<string, RetypedColumn> retyped_columns;
	// (source type, target type) of each compare column, by lower-case name
	std::unordered_map<string, std::pair<LogicalType, LogicalType>> compare_types;
	// diff_joindiff(float_tolerance := ...): numeric compare columns with |s - t| <= tolerance
	// are equal; 0 compares exactly
	double float_tolerance = 0;
	// diff_hashdiff(float_precision := ...): FLOAT/DOUBLE compare columns are rounded to this many
	// decimal digits before the comparison; negative: no rounding
	int32_t float_precision = -1;
};

// Note the columns of `names` whose type differs between the two tables, with a trace warning.
void PlanTypeChanges(const string &function_name, const vector<string> &names, const string &role,
                     const vector<ResolvedColumn> &source_columns, const vector<ResolvedColumn> &target_columns,
                     DiffColumnPlan &plan) {
	for (const auto &name : names) {
		auto &source_type = ColumnType(source_columns, name);
		auto &target_type = ColumnType(target_columns, name);
		if (source_type == target_type) {
			continue;
		}
		auto form = ChooseComparisonForm(source_type, target_type);
		plan.retyped_columns[StringUtil::Lower(name)] = {form, source_type, target_type};
		auto level = form == ComparisonForm::RAW && IsLosslessNumericWidening(source_type, target_type)
		                 ? AnofoxLogLevel::Debug
		                 : AnofoxLogLevel::Warn;
		const char *how = form == ComparisonForm::TEXT            ? "; compared as VARCHAR"
		                  : form == ComparisonForm::UTC_TIMESTAMP ? "; compared as UTC TIMESTAMP"
		                                                          : "; compared by numeric value";
		AnofoxTrace(level, function_name + ": " + role + " column '" + name + "' changed type " +
		                                      source_type.ToString() + " -> " + target_type.ToString() + how);
	}
}

// Validate the requested key/compare columns against both table schemas and
// resolve the effective compare set (defaults to the shared non-key columns).
DiffColumnPlan ResolveCompareColumns(ClientContext &context, const string &function_name, const string &source_table,
                                     const string &target_table, const vector<string> &primary_keys,
                                     const vector<string> &compare_columns) {
	auto source_columns = GetRelationColumns(context, function_name, source_table);
	auto target_columns = GetRelationColumns(context, function_name, target_table);
	auto source_set = MakeColumnSet(ColumnNames(source_columns));
	auto target_set = MakeColumnSet(ColumnNames(target_columns));

	// Every target column is in the output (keys, compared or not); source columns are not
	RejectReservedColumnNames(function_name, source_columns, "source", source_table, false);
	RejectReservedColumnNames(function_name, target_columns, "target", target_table, true);

	ValidatePrimaryKeys(function_name, primary_keys, source_set, "source", source_table);
	ValidatePrimaryKeys(function_name, primary_keys, target_set, "target", target_table);

	DiffColumnPlan plan;
	if (!compare_columns.empty()) {
		ValidateCompareColumns(function_name, compare_columns, source_set, "source", source_table);
		ValidateCompareColumns(function_name, compare_columns, target_set, "target", target_table);
		plan.compare_columns = compare_columns;
	} else {
		// Default: compare every non-key column the two tables share, in target
		// column order (the output projects the target side)
		auto pk_set = MakeColumnSet(primary_keys);
		vector<string> target_only;
		for (const auto &column : target_columns) {
			auto lower = StringUtil::Lower(column.name);
			if (pk_set.find(lower) != pk_set.end()) {
				continue;
			}
			if (source_set.find(lower) != source_set.end()) {
				plan.compare_columns.push_back(column.name);
			} else {
				target_only.push_back(column.name);
			}
		}
		vector<string> source_only;
		for (const auto &column : source_columns) {
			if (target_set.find(StringUtil::Lower(column.name)) == target_set.end()) {
				source_only.push_back(column.name);
			}
		}
		// Schema drift is not a row change: columns on one side only are not compared
		if (!source_only.empty() || !target_only.empty()) {
			AnofoxTrace(AnofoxLogLevel::Warn,
			            function_name + ": columns present on one side only are not compared (source only: [" +
			                StringUtil::Join(source_only, ", ") + "], target only: [" +
			                StringUtil::Join(target_only, ", ") + "])");
		}
	}
	PlanTypeChanges(function_name, primary_keys, "key", source_columns, target_columns, plan);
	PlanTypeChanges(function_name, plan.compare_columns, "compare", source_columns, target_columns, plan);
	for (const auto &name : plan.compare_columns) {
		plan.compare_types[StringUtil::Lower(name)] = {ColumnType(source_columns, name),
		                                               ColumnType(target_columns, name)};
	}
	return plan;
}

} // anonymous namespace

//===--------------------------------------------------------------------===//
// Argument resolution
//===--------------------------------------------------------------------===//

// Every parameter can be passed positionally or by name (`include_all := true`).
// Positional values are read first; a named value overrides the positional
// value of the same parameter.
struct DiffArguments {
	string source_table;
	string target_table;
	vector<string> primary_keys;
};

// The value of parameter `name` at positional `index`, or nullptr when the call
// passes it neither by name nor positionally.
static const Value *ResolveArgument(const TableFunctionBindInput &input, idx_t index, const string &name) {
	auto named = duckdb_compat::FindNamedParameter(input.named_parameters, name);
	if (named) {
		return named;
	}
	return index < input.inputs.size() ? &input.inputs[index] : nullptr;
}

// Resolve source_table, target_table and the primary key, which both diff
// functions share. The key has two names: primary_key (one column) and
// primary_keys (a list), both at positional index 2.
static DiffArguments ResolveDiffArguments(const string &function_name, const TableFunctionBindInput &input) {
	DiffArguments args;
	auto source_table = ResolveArgument(input, 0, "source_table");
	auto target_table = ResolveArgument(input, 1, "target_table");
	args.source_table = RequireNonNullArgument(source_table, function_name, "source_table");
	args.target_table = RequireNonNullArgument(target_table, function_name, "target_table");

	auto named_key = duckdb_compat::FindNamedParameter(input.named_parameters, "primary_key");
	auto named_keys = duckdb_compat::FindNamedParameter(input.named_parameters, "primary_keys");
	if (named_key && named_keys) {
		throw BinderException("%s: pass either primary_key or primary_keys, not both", function_name);
	}
	const Value *primary_key = named_key ? named_key : named_keys;
	if (!primary_key && input.inputs.size() > 2) {
		primary_key = &input.inputs[2];
	}
	if (!primary_key) {
		throw BinderException("%s: primary_key is required (a column name, or a list of names as primary_keys)",
		                      function_name);
	}
	RequireNonNullArgument(primary_key, function_name, named_keys ? "primary_keys" : "primary_key");
	args.primary_keys = ParseColumnList(*primary_key);
	if (args.primary_keys.empty()) {
		throw BinderException("%s: Primary key(s) cannot be empty", function_name);
	}
	return args;
}

//===--------------------------------------------------------------------===//
// JoinDiff Bind Replace - Generate SQL Query
//===--------------------------------------------------------------------===//

// ParseSubquery is a shared helper from anofox_sql_utils.hpp.

// A diff needs a unique primary key on both sides: with a repeated key every
// source row joins every target row of that key and the diff reports false
// changes. The guard is a one-row CTE that looks for one repeated key per table
// (GROUP BY groups NULLs together, matching the NULL-safe join) and raises an
// error() naming it; without a repeated key its column ok is true, and the
// filter on it (KEY_GUARD_FILTER) keeps every row. Both tables are checked in
// one subquery that prefers the source table and the smallest key, and error()
// runs only on that single row, so the message is the same on every run (two
// separate guards raced and named either table). Both join sides filter on the
// guard, so it fails before the join even when one side is empty, and the CTE is
// MATERIALIZED, so the cost stays one GROUP BY over the key per table. It runs
// inside the diff query itself, so it sees everything the diff sees (TEMP
// tables, views, uncommitted rows).
constexpr const char *KEY_GUARD_FILTER = " WHERE (SELECT __anofox_key_guard.ok FROM __anofox_key_guard)";

static string BuildRepeatedKeyMessages(const string &function_name, const string &table_name, const string &side,
                                       int side_order, const vector<string> &primary_keys) {
	string key_cols;
	string key_desc = "''";
	for (size_t i = 0; i < primary_keys.size(); i++) {
		// Qualified, so a key named like the select aliases side/msg still means the key column
		auto col = "__anofox_keys." + QuoteSqlIdentifier(primary_keys[i]);
		key_cols += (i > 0 ? ", " : "") + col;
		key_desc += " || '" + string(i > 0 ? ", " : "") + EscapeSqlStringLiteral(primary_keys[i]) +
		            " = ' || COALESCE(CAST(" + col + " AS VARCHAR), 'NULL')";
	}
	string prefix = function_name + ": primary key is not unique in " + side + " table '" + table_name + "' (";
	return "(SELECT " + std::to_string(side_order) + " AS side, '" + EscapeSqlStringLiteral(prefix) + "' || " +
	       key_desc + " || ' appears ' || CAST(COUNT(*) AS VARCHAR) || ' times)' AS msg FROM " +
	       BuildQueryTableRef(table_name) + " AS __anofox_keys GROUP BY " + key_cols + " HAVING COUNT(*) > 1 ORDER BY " + key_cols +
	       " LIMIT 1)";
}

static string BuildUniqueKeyGuardCTE(const string &function_name, const string &source_table,
                                     const string &target_table, const vector<string> &primary_keys) {
	return "__anofox_key_guard AS MATERIALIZED (SELECT (SELECT error(msg) FROM (SELECT msg FROM (" +
	       BuildRepeatedKeyMessages(function_name, source_table, "source", 0, primary_keys) + " UNION ALL " +
	       BuildRepeatedKeyMessages(function_name, target_table, "target", 1, primary_keys) +
	       ") ORDER BY side LIMIT 1)) IS NULL AS ok)";
}

// `side`.`column` ("s" source, "t" target) in the form it is compared in (see ComparisonForm)
static string SideColumnSQL(const string &side, const string &column, const DiffColumnPlan &plan) {
	string ref = side + "." + QuoteSqlIdentifier(column);
	auto entry = plan.retyped_columns.find(StringUtil::Lower(column));
	if (entry == plan.retyped_columns.end() || entry->second.form == ComparisonForm::RAW) {
		return ref;
	}
	auto &type = side == "s" ? entry->second.source_type : entry->second.target_type;
	if (entry->second.form == ComparisonForm::UTC_TIMESTAMP) {
		return UtcTimestampSQL(ref, type);
	}
	return UtcTextSQL(ref, type);
}

static bool IsFloatingPoint(const LogicalType &type) {
	return type.id() == LogicalTypeId::FLOAT || type.id() == LogicalTypeId::DOUBLE;
}

// Whether compare column `column` differs between the source and target row, as SQL. By default
// `IS DISTINCT FROM` on the compared form (SideColumnSQL). With float_precision a FLOAT/DOUBLE
// side compared by value is rounded first; with float_tolerance two non-NULL numeric values
// within the tolerance are equal (the difference is taken in DOUBLE). NULL handling stays that
// of IS DISTINCT FROM: NULL equals NULL, NULL differs from a value.
static string ColumnDiffersSQL(const string &column, const DiffColumnPlan &plan) {
	auto source = SideColumnSQL("s", column, plan);
	auto target = SideColumnSQL("t", column, plan);
	auto types = plan.compare_types.find(StringUtil::Lower(column));
	if (types == plan.compare_types.end()) {
		return source + " IS DISTINCT FROM " + target;
	}
	auto &source_type = types->second.first;
	auto &target_type = types->second.second;
	bool by_value = source_type == target_type || (source_type.IsNumeric() && target_type.IsNumeric());
	if (by_value && plan.float_precision >= 0) {
		auto precision = std::to_string(plan.float_precision);
		if (IsFloatingPoint(source_type)) {
			source = "round(" + source + ", " + precision + ")";
		}
		if (IsFloatingPoint(target_type)) {
			target = "round(" + target + ", " + precision + ")";
		}
	}
	string differs = source + " IS DISTINCT FROM " + target;
	if (plan.float_tolerance > 0 && source_type.IsNumeric() && target_type.IsNumeric()) {
		auto tolerance = "CAST('" + Value::DOUBLE(plan.float_tolerance).ToString() + "' AS DOUBLE)";
		differs = "(" + differs + " AND NOT (" + source + " IS NOT NULL AND " + target + " IS NOT NULL AND abs(CAST(" +
		          source + " AS DOUBLE) - CAST(" + target + " AS DOUBLE)) <= " + tolerance + "))";
	}
	return differs;
}

// The changed_columns output column: for a 'changed' row the compare columns that differ, in
// compare order; [] for an 'unchanged' row; NULL for an 'added' or 'removed' row, which has no
// counterpart to compare.
static string ChangedColumnsSQL(const DiffColumnPlan &plan) {
	string list = "[]::VARCHAR[]";
	if (!plan.compare_columns.empty()) {
		list = "list_filter([";
		for (size_t i = 0; i < plan.compare_columns.size(); i++) {
			auto &column = plan.compare_columns[i];
			list += (i > 0 ? ", " : "") + string("CASE WHEN ") + ColumnDiffersSQL(column, plan) + " THEN '" +
			        EscapeSqlStringLiteral(column) + "' END";
		}
		list += "]::VARCHAR[], lambda x: x IS NOT NULL)";
	}
	return "CASE WHEN s." + string(SOURCE_PRESENT_MARKER) + " IS NULL OR t." + string(TARGET_PRESENT_MARKER) +
	       " IS NULL THEN NULL::VARCHAR[] ELSE " + list + " END AS changed_columns";
}

// The NULL-safe join condition on the key columns; `left` and `right` render the i-th key of their
// side. Rows whose key components are NULL still match their counterpart on the other side.
template <class LEFT, class RIGHT>
static string KeyJoinConditionSQL(idx_t key_count, LEFT &&left, RIGHT &&right) {
	string condition;
	for (idx_t i = 0; i < key_count; i++) {
		condition += (i > 0 ? " AND " : "") + left(i) + " IS NOT DISTINCT FROM " + right(i);
	}
	return condition;
}

// A diff side as a subquery with all its columns and the constant presence marker. The table is
// referenced through query_table(), so hostile and schema-qualified names are handled by the
// shared quoting helpers.
static string MarkedSideSQL(const char *marker, const string &table_name, const string &filter) {
	return "(SELECT true AS " + string(marker) + ", * FROM " + BuildQueryTableRef(table_name) + filter + ")";
}

// The output columns of a diff over the joined sides s and t (MarkedSideSQL): diff_type, the key
// columns (`key_select`), the other target columns and changed_columns.
static string DiffSelectListSQL(const string &key_select, const vector<string> &primary_keys,
                                const DiffColumnPlan &plan) {
	const auto &compare_columns = plan.compare_columns;
	// Classify rows via the side-presence markers (robust against NULL keys)
	string sql = "SELECT ";
	sql += "CASE ";
	sql += "WHEN s." + string(SOURCE_PRESENT_MARKER) + " IS NULL THEN 'added' ";
	sql += "WHEN t." + string(TARGET_PRESENT_MARKER) + " IS NULL THEN 'removed' ";

	// Compare the resolved columns one by one; the compare set was validated
	// against both schemas at bind time
	if (!compare_columns.empty()) {
		sql += "WHEN (";
		for (size_t i = 0; i < compare_columns.size(); i++) {
			if (i > 0) {
				sql += " OR ";
			}
			sql += ColumnDiffersSQL(compare_columns[i], plan);
		}
		sql += ") THEN 'changed' ";
	}

	sql += "ELSE 'unchanged' END AS diff_type, ";
	sql += key_select;

	// Add all columns from target except primary keys and the presence marker
	// (showing target values for changed rows)
	sql += ", t.* EXCLUDE (";
	sql += string(TARGET_PRESENT_MARKER);
	for (size_t i = 0; i < primary_keys.size(); i++) {
		sql += ", " + QuoteSqlIdentifier(primary_keys[i]);
	}
	return sql + "), " + ChangedColumnsSQL(plan);
}

// Drop the unchanged rows of a diff query. The filter names the qualified output column: in the
// join's WHERE an unqualified diff_type would bind to a source column of that name instead of the
// computed classification.
static string OnlyDifferencesSQL(const string &diff_sql) {
	return "SELECT * FROM (" + diff_sql + ") AS __anofox_diff WHERE __anofox_diff.diff_type != 'unchanged'";
}

static string GenerateJoinDiffSQL(const string &function_name, const string &source_table,
                                  const string &target_table, const vector<string> &primary_keys,
                                  const DiffColumnPlan &plan, bool include_all) {
	auto source_key = [&](idx_t i) { return SideColumnSQL("s", primary_keys[i], plan); };
	auto target_key = [&](idx_t i) { return SideColumnSQL("t", primary_keys[i], plan); };
	string key_select;
	for (idx_t i = 0; i < primary_keys.size(); i++) {
		key_select += (i > 0 ? ", " : "") + string("COALESCE(") + source_key(i) + ", " + target_key(i) + ") AS " +
		              QuoteSqlIdentifier(primary_keys[i]);
	}
	string sql = DiffSelectListSQL(key_select, primary_keys, plan) + " FROM " +
	             MarkedSideSQL(SOURCE_PRESENT_MARKER, source_table, KEY_GUARD_FILTER) + " s FULL OUTER JOIN " +
	             MarkedSideSQL(TARGET_PRESENT_MARKER, target_table, KEY_GUARD_FILTER) + " t ON " +
	             KeyJoinConditionSQL(primary_keys.size(), source_key, target_key);
	return "WITH " + BuildUniqueKeyGuardCTE(function_name, source_table, target_table, primary_keys) + " " +
	       (include_all ? sql : OnlyDifferencesSQL(sql));
}

//===--------------------------------------------------------------------===//
// HashDiff - two-phase, hash-first
//===--------------------------------------------------------------------===//

// The type both sides of a numeric compare column are cast to before hashing, so that equal values
// hash equally across a type change; empty when the types are the same. A cast must not fail (it
// also runs for rows without a counterpart) and must not map two different values to one, which
// would hide a change. Pairs without a common exact type are hashed as text: equal values may then
// hash differently (1 vs 1.00), which only sends the row to the exact comparison of phase 2.
static string CommonHashType(const LogicalType &source_type, const LogicalType &target_type) {
	if (source_type == target_type) {
		return string();
	}
	if (IsFloatingPoint(source_type) || IsFloatingPoint(target_type)) {
		return "DOUBLE"; // the comparison itself is no finer than DOUBLE
	}
	auto is_hugeint = [](const LogicalType &type) {
		return type.id() == LogicalTypeId::HUGEINT || type.id() == LogicalTypeId::UHUGEINT;
	};
	if (source_type.id() == LogicalTypeId::DECIMAL || target_type.id() == LogicalTypeId::DECIMAL) {
		uint8_t source_width = 0, source_scale = 0, target_width = 0, target_scale = 0;
		if (is_hugeint(source_type) || is_hugeint(target_type) ||
		    !source_type.GetDecimalProperties(source_width, source_scale) ||
		    !target_type.GetDecimalProperties(target_width, target_scale)) {
			return "VARCHAR";
		}
		int scale = std::max<int>(source_scale, target_scale);
		int integer_digits = std::max<int>(source_width - source_scale, target_width - target_scale);
		constexpr int MAX_DECIMAL_WIDTH = 38;
		return integer_digits + scale <= MAX_DECIMAL_WIDTH ? "DECIMAL(38, " + std::to_string(scale) + ")" : "VARCHAR";
	}
	if (IsUnsignedInteger(source_type) && IsUnsignedInteger(target_type)) {
		return "UHUGEINT";
	}
	bool has_uhugeint =
	    source_type.id() == LogicalTypeId::UHUGEINT || target_type.id() == LogicalTypeId::UHUGEINT;
	return has_uhugeint ? "VARCHAR" : "HUGEINT";
}

// Compare column `column` of `side` ("s" or "t") as an argument of the row hash: values that
// ColumnDiffersSQL finds different never become the same argument.
static string HashArgumentSQL(const string &side, const string &column, const DiffColumnPlan &plan) {
	auto expr = SideColumnSQL(side, column, plan);
	auto types = plan.compare_types.find(StringUtil::Lower(column));
	if (types == plan.compare_types.end()) {
		return expr;
	}
	auto &source_type = types->second.first;
	auto &target_type = types->second.second;
	if (source_type != target_type && !(source_type.IsNumeric() && target_type.IsNumeric())) {
		return expr; // SideColumnSQL gave both sides the same type (text or UTC timestamp)
	}
	if (plan.float_precision >= 0 && IsFloatingPoint(side == "s" ? source_type : target_type)) {
		expr = "round(" + expr + ", " + std::to_string(plan.float_precision) + ")";
	}
	auto common_type = CommonHashType(source_type, target_type);
	if (!common_type.empty()) {
		expr = "CAST(" + expr + " AS " + common_type + ")";
	}
	if (IsFloatingPoint(source_type) || IsFloatingPoint(target_type)) {
		// -0.0 equals 0.0; NULL and NaN fall through to ELSE
		expr = "CASE WHEN " + expr + " = 0 THEN 0.0 ELSE " + expr + " END";
	}
	return expr;
}

// One side of phase 1: presence marker, key columns (in the compared form) and the row hash
static string HashedSideSQL(const string &side, const char *marker, const string &table_name,
                            const vector<string> &primary_keys, const DiffColumnPlan &plan) {
	string sql = "SELECT true AS " + string(marker);
	for (idx_t i = 0; i < primary_keys.size(); i++) {
		sql += ", " + SideColumnSQL(side, primary_keys[i], plan) + " AS __anofox_pk_" + std::to_string(i);
	}
	string arguments;
	for (auto &column : plan.compare_columns) {
		arguments += (arguments.empty() ? "" : ", ") + HashArgumentSQL(side, column, plan);
	}
	sql += ", " + (arguments.empty() ? string("CAST(0 AS UBIGINT)") : "hash(" + arguments + ")") + " AS __anofox_hash";
	return sql + " FROM " + BuildQueryTableRef(table_name) + " AS " + side + KEY_GUARD_FILTER;
}

// Phase 1 joins only the keys and one 64-bit hash of the compare columns per row and keeps the keys
// that are added, removed or whose hashes differ. Phase 2 reads the full rows of those keys only
// and classifies them exactly like diff_joindiff, so a hash that differs for equal values costs
// time but never reports a change. (Two different rows of one key with the same 64-bit hash, a
// chance of about 1 in 2^64 per row, would be missed.)
// The keys are carried per side, not coalesced: a key retyped to a coarser type (BIGINT -> DOUBLE)
// would otherwise find several rows of the finer side. Phase 2 joins on the presence markers too,
// as an equality, so an added row with a NULL key does not find a source row with a NULL key.
static string GenerateHashDiffSQL(const string &function_name, const string &source_table,
                                  const string &target_table, const vector<string> &primary_keys,
                                  const DiffColumnPlan &plan) {
	const string source_present = SOURCE_PRESENT_MARKER;
	const string target_present = TARGET_PRESENT_MARKER;
	auto numbered = [](const char *prefix) {
		return [prefix](idx_t i) { return prefix + std::to_string(i); };
	};

	string sql = "WITH " + BuildUniqueKeyGuardCTE(function_name, source_table, target_table, primary_keys);
	sql += ", __anofox_s_hashes AS (" +
	       HashedSideSQL("s", SOURCE_PRESENT_MARKER, source_table, primary_keys, plan) + ")";
	sql += ", __anofox_t_hashes AS (" +
	       HashedSideSQL("t", TARGET_PRESENT_MARKER, target_table, primary_keys, plan) + ")";
	sql += ", __anofox_diff_keys AS MATERIALIZED (SELECT s." + source_present + ", t." + target_present;
	string key_select;
	for (idx_t i = 0; i < primary_keys.size(); i++) {
		auto index = std::to_string(i);
		sql += ", s.__anofox_pk_" + index + " AS __anofox_s_pk_" + index;
		sql += ", t.__anofox_pk_" + index + " AS __anofox_t_pk_" + index;
		key_select += (i > 0 ? ", " : "") + string("COALESCE(k.__anofox_s_pk_") + index + ", k.__anofox_t_pk_" + index +
		              ") AS " + QuoteSqlIdentifier(primary_keys[i]);
	}
	sql += " FROM __anofox_s_hashes AS s FULL OUTER JOIN __anofox_t_hashes AS t ON " +
	       KeyJoinConditionSQL(primary_keys.size(), numbered("s.__anofox_pk_"), numbered("t.__anofox_pk_")) +
	       " WHERE s." + source_present + " IS NULL OR t." + target_present +
	       " IS NULL OR s.__anofox_hash IS DISTINCT FROM t.__anofox_hash) ";

	auto source_key = [&](idx_t i) { return SideColumnSQL("s", primary_keys[i], plan); };
	auto target_key = [&](idx_t i) { return SideColumnSQL("t", primary_keys[i], plan); };
	return sql +
	       OnlyDifferencesSQL(
	           DiffSelectListSQL(key_select, primary_keys, plan) + " FROM __anofox_diff_keys AS k LEFT JOIN " +
	           MarkedSideSQL(SOURCE_PRESENT_MARKER, source_table, "") + " s ON k." + source_present + " = s." +
	           source_present + " AND " +
	           KeyJoinConditionSQL(primary_keys.size(), source_key, numbered("k.__anofox_s_pk_")) + " LEFT JOIN " +
	           MarkedSideSQL(TARGET_PRESENT_MARKER, target_table, "") + " t ON k." + target_present + " = t." +
	           target_present + " AND " +
	           KeyJoinConditionSQL(primary_keys.size(), target_key, numbered("k.__anofox_t_pk_")));
}

static unique_ptr<TableRef> JoinDiffBindReplace(ClientContext &context, TableFunctionBindInput &input) {
	PostHogTelemetry::Instance().RecordFunctionCall("diff_joindiff");
	// Parameters (positional index, or by name; a named value overrides):
	// 0: source_table (VARCHAR)
	// 1: target_table (VARCHAR)
	// 2: primary_key (VARCHAR) / primary_keys (LIST<VARCHAR>)
	// 3: compare_columns (LIST<VARCHAR>, optional)
	// 4: include_all (BOOLEAN, optional)
	auto args = ResolveDiffArguments("diff_joindiff", input);

	// Parse compare columns (optional, NULL means the default set)
	vector<string> compare_columns;
	auto compare_value = ResolveArgument(input, 3, "compare_columns");
	if (compare_value && !compare_value->IsNull()) {
		compare_columns = ParseColumnList(*compare_value);
	}

	// Parse include_all (optional, default false)
	bool include_all = false;
	auto include_all_value = ResolveArgument(input, 4, "include_all");
	if (include_all_value && !include_all_value->IsNull()) {
		include_all = include_all_value->GetValue<bool>();
	}

	// float_tolerance (named only, default 0 = exact)
	double float_tolerance = 0;
	auto tolerance_value = duckdb_compat::FindNamedParameter(input.named_parameters, "float_tolerance");
	if (tolerance_value && !tolerance_value->IsNull()) {
		float_tolerance = tolerance_value->GetValue<double>();
		if (!std::isfinite(float_tolerance) || float_tolerance < 0) {
			throw BinderException("diff_joindiff: float_tolerance must be a finite number >= 0 (got %s)",
			                      tolerance_value->ToString());
		}
	}

	// Validate both schemas and resolve the effective compare set
	auto plan = ResolveCompareColumns(context, "diff_joindiff", args.source_table, args.target_table,
	                                  args.primary_keys, compare_columns);
	plan.float_tolerance = float_tolerance;
	if (float_tolerance > 0) {
		AnofoxTrace(AnofoxLogLevel::Debug, "diff_joindiff: numeric compare columns within " +
		                                       tolerance_value->ToString() + " count as equal");
	}

	// Generate SQL query
	string sql = GenerateJoinDiffSQL("diff_joindiff", args.source_table, args.target_table, args.primary_keys,
	                                 plan, include_all);

	// Parse and return as SubqueryRef
	auto subquery_ref = ParseSubquery(sql, context,
	                                  "Failed to parse generated diff query");
	return std::move(subquery_ref);
}

// HashDiff bind_replace - the two-phase plan of GenerateHashDiffSQL
static unique_ptr<TableRef> HashDiffBindReplace(ClientContext &context, TableFunctionBindInput &input) {
	PostHogTelemetry::Instance().RecordFunctionCall("diff_hashdiff");

	// The bisection algorithm behind bisection_threshold/bisection_factor (positional 3 and 4)
	// is not implemented; reject the parameters, passed positionally or by name, instead of
	// silently ignoring them
	if (ResolveArgument(input, 3, "bisection_threshold") || ResolveArgument(input, 4, "bisection_factor")) {
		throw BinderException("diff_hashdiff: the bisection_threshold/bisection_factor parameters are not implemented "
		                      "yet; remove them (diff_hashdiff compares one hash per row and returns the same "
		                      "differences as diff_joindiff)");
	}

	auto args = ResolveDiffArguments("diff_hashdiff", input);

	// compare_columns (named only, NULL or omitted: all shared non-key columns)
	vector<string> compare_columns;
	auto compare_value = duckdb_compat::FindNamedParameter(input.named_parameters, "compare_columns");
	if (compare_value) {
		compare_columns = ParseColumnList(*compare_value);
	}

	// float_precision (named only, default: no rounding)
	int32_t float_precision = -1;
	auto precision_value = duckdb_compat::FindNamedParameter(input.named_parameters, "float_precision");
	if (precision_value && !precision_value->IsNull()) {
		float_precision = precision_value->GetValue<int32_t>();
		if (float_precision < 0) {
			throw BinderException("diff_hashdiff: float_precision must be >= 0 (got %s)", precision_value->ToString());
		}
	}

	// Validate both schemas and resolve the effective compare set
	auto plan = ResolveCompareColumns(context, "diff_hashdiff", args.source_table, args.target_table,
	                                  args.primary_keys, compare_columns);
	plan.float_precision = float_precision;
	AnofoxTrace(AnofoxLogLevel::Debug, "diff_hashdiff: hashing " + std::to_string(plan.compare_columns.size()) +
	                                       " compare column(s) per row");
	if (float_precision >= 0) {
		AnofoxTrace(AnofoxLogLevel::Debug, "diff_hashdiff: FLOAT/DOUBLE compare columns rounded to " +
		                                       std::to_string(float_precision) + " decimal digit(s)");
	}

	string sql =
	    GenerateHashDiffSQL("diff_hashdiff", args.source_table, args.target_table, args.primary_keys, plan);

	// Parse and return as SubqueryRef
	auto subquery_ref = ParseSubquery(sql, context,
	                                  "Failed to parse generated hashdiff query");
	return std::move(subquery_ref);
}

//===--------------------------------------------------------------------===//
// diff_schema - column-level schema drift between two tables
//===--------------------------------------------------------------------===//

// One output row of diff_schema; an empty type means the column is absent on that side.
struct SchemaDriftRow {
	string column_name;
	string source_type;
	string target_type;
	const char *drift;
};

// Compare the columns of both relations (case-insensitively, like the row diffs): the source
// columns in source order, then the target-only columns in target order.
static vector<SchemaDriftRow> ComputeSchemaDrift(const vector<ResolvedColumn> &source_columns,
                                                 const vector<ResolvedColumn> &target_columns) {
	vector<SchemaDriftRow> rows;
	for (auto &source : source_columns) {
		auto source_type = source.type.ToString();
		const ResolvedColumn *target = nullptr;
		for (auto &candidate : target_columns) {
			if (StringUtil::CIEquals(candidate.name, source.name)) {
				target = &candidate;
				break;
			}
		}
		if (!target) {
			rows.push_back({source.name, source_type, "", "removed"});
			continue;
		}
		auto target_type = target->type.ToString();
		rows.push_back({source.name, source_type, target_type, source_type == target_type ? "same" : "retyped"});
	}
	auto source_set = MakeColumnSet(ColumnNames(source_columns));
	for (auto &target : target_columns) {
		if (source_set.find(StringUtil::Lower(target.name)) == source_set.end()) {
			rows.push_back({target.name, "", target.type.ToString(), "added"});
		}
	}
	return rows;
}

static string SqlStringOrNull(const string &value) {
	return value.empty() ? "NULL" : "'" + EscapeSqlStringLiteral(value) + "'";
}

static unique_ptr<TableRef> SchemaDiffBindReplace(ClientContext &context, TableFunctionBindInput &input) {
	PostHogTelemetry::Instance().RecordFunctionCall("diff_schema");
	const string function_name = "diff_schema";
	auto source_table = RequireNonNullArgument(ResolveArgument(input, 0, "source_table"), function_name, "source_table");
	auto target_table = RequireNonNullArgument(ResolveArgument(input, 1, "target_table"), function_name, "target_table");

	// The catalog lookup runs through the caller's context, so TEMP tables and views resolve
	auto source_columns = GetRelationColumns(context, function_name, source_table);
	auto target_columns = GetRelationColumns(context, function_name, target_table);
	auto rows = ComputeSchemaDrift(source_columns, target_columns);

	idx_t drift_count = 0;
	string values;
	for (auto &row : rows) {
		values += values.empty() ? "" : ", ";
		values += "(" + SqlStringOrNull(row.column_name) + ", " + SqlStringOrNull(row.source_type) + ", " +
		          SqlStringOrNull(row.target_type) + ", '" + row.drift + "')";
		drift_count += string(row.drift) != "same";
	}
	AnofoxTrace(AnofoxLogLevel::Debug, function_name + ": '" + source_table + "' -> '" + target_table + "': " +
	                                       std::to_string(rows.size()) + " columns, " + std::to_string(drift_count) +
	                                       " with drift");

	// Every relation has at least one column, so VALUES is never empty; the casts fix the
	// column types when one side is NULL in every row
	string sql = "SELECT CAST(column_name AS VARCHAR) AS column_name, CAST(source_type AS VARCHAR) AS source_type, "
	             "CAST(target_type AS VARCHAR) AS target_type, CAST(drift AS VARCHAR) AS drift FROM (VALUES " +
	             values + ") AS drift_rows(column_name, source_type, target_type, drift)";
	return ParseSubquery(sql, context, "Failed to parse generated diff_schema query");
}

// Named parameters shared by both diff functions. Every overload declares all
// of them, so any parameter can be passed by name next to positional ones.
static void AddCommonDiffNamedParameters(TableFunction &fn) {
	duckdb_compat::AddNamedParameter(fn, "source_table", LogicalType(LogicalTypeId::VARCHAR));
	duckdb_compat::AddNamedParameter(fn, "target_table", LogicalType(LogicalTypeId::VARCHAR));
	duckdb_compat::AddNamedParameter(fn, "primary_key", LogicalType(LogicalTypeId::VARCHAR));
	duckdb_compat::AddNamedParameter(fn, "primary_keys", LogicalType::LIST(LogicalType(LogicalTypeId::VARCHAR)));
}

static void AddJoinDiffNamedParameters(TableFunction &fn) {
	AddCommonDiffNamedParameters(fn);
	duckdb_compat::AddNamedParameter(fn, "compare_columns", LogicalType::LIST(LogicalType(LogicalTypeId::VARCHAR)));
	duckdb_compat::AddNamedParameter(fn, "include_all", LogicalType(LogicalTypeId::BOOLEAN));
	duckdb_compat::AddNamedParameter(fn, "float_tolerance", LogicalType(LogicalTypeId::DOUBLE));
}

static void AddHashDiffNamedParameters(TableFunction &fn) {
	AddCommonDiffNamedParameters(fn);
	duckdb_compat::AddNamedParameter(fn, "compare_columns", LogicalType::LIST(LogicalType(LogicalTypeId::VARCHAR)));
	// Declared so they reach the bind, which rejects them as not implemented
	duckdb_compat::AddNamedParameter(fn, "bisection_threshold", LogicalType(LogicalTypeId::BIGINT));
	duckdb_compat::AddNamedParameter(fn, "bisection_factor", LogicalType(LogicalTypeId::BIGINT));
	duckdb_compat::AddNamedParameter(fn, "float_precision", LogicalType(LogicalTypeId::INTEGER));
}

// Add one overload per positional signature to `set`, all sharing the same
// bind_replace and named parameters.
static void AddDiffOverloads(TableFunctionSet &set, const char *name, decltype(TableFunction::bind_replace) bind_replace,
                             const vector<vector<LogicalType>> &signatures, void (*add_named_parameters)(TableFunction &)) {
	for (const auto &arguments : signatures) {
		TableFunction fn(name, arguments, nullptr, nullptr);
		fn.bind_replace = bind_replace;
		add_named_parameters(fn);
		set.AddFunction(std::move(fn));
	}
}

void RegisterDiffFunctions(ExtensionLoader &loader) {
	// The diff functions are implemented purely as bind_replace SQL rewrites:
	// they accept table NAMES (VARCHAR) and expand into a FULL OUTER JOIN query
	// that DuckDB optimizes and executes natively (diff_hashdiff: a join of keys
	// and row hashes first, see GenerateHashDiffSQL).

	const LogicalType varchar_type(LogicalTypeId::VARCHAR);
	const LogicalType list_type = LogicalType::LIST(varchar_type);
	const LogicalType boolean_type(LogicalTypeId::BOOLEAN);
	const LogicalType bigint_type(LogicalTypeId::BIGINT);

	// Register anofox_tab_diff_joindiff with all overloads (alias: diff_joindiff).
	// The overloads with fewer than three positional arguments exist for calls
	// that pass the remaining parameters by name.
	TableFunctionSet joindiff_set("anofox_tab_diff_joindiff");
	AddDiffOverloads(joindiff_set, "anofox_tab_diff_joindiff", DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, JoinDiffBindReplace),
	                 {{},
	                  {varchar_type},
	                  {varchar_type, varchar_type},
	                  // Single primary key (VARCHAR primary_key)
	                  {varchar_type, varchar_type, varchar_type},
	                  {varchar_type, varchar_type, varchar_type, list_type},
	                  {varchar_type, varchar_type, varchar_type, list_type, boolean_type},
	                  // Compound primary keys (LIST<VARCHAR> primary_keys)
	                  {varchar_type, varchar_type, list_type},
	                  {varchar_type, varchar_type, list_type, list_type},
	                  {varchar_type, varchar_type, list_type, list_type, boolean_type}},
	                 AddJoinDiffNamedParameters);

	{
		FunctionDescription desc;
		desc.description = "Computes a row-level diff between two tables using a primary key (VARCHAR or VARCHAR[]), returning rows that were added, removed, or changed. Primary keys are matched NULL-safely (IS NOT DISTINCT FROM). float_tolerance := DOUBLE treats numeric compare columns within that absolute difference as equal.";
		desc.parameter_names = {"source_table", "target_table", "primary_key", "compare_columns", "include_all"};
		desc.examples = {"SELECT * FROM diff_joindiff('orders_v1', 'orders_v2', 'order_id');",
		                 "SELECT * FROM diff_joindiff('orders_v1', 'orders_v2', ['order_id', 'line_id']);"};
		desc.categories = {"diff", "data-quality"};

		RegisterTableFunctionSetWithAlias(loader, joindiff_set, "diff_joindiff", {std::move(desc)});
	}

	//===--------------------------------------------------------------------===//
	// HashDiff Function Registration
	// Note: The bisection_threshold/bisection_factor overloads and named
	// parameters remain registered so that callers get a clear "not
	// implemented" binder error instead of a generic overload-resolution
	// failure or silently ignored parameters. compare_columns is named only,
	// because the fourth positional argument is bisection_threshold.
	// include_all is not declared, so passing it is a binder error.
	//===--------------------------------------------------------------------===//

	// Register anofox_tab_diff_hashdiff with all overloads (alias: diff_hashdiff)
	TableFunctionSet hashdiff_set("anofox_tab_diff_hashdiff");
	AddDiffOverloads(hashdiff_set, "anofox_tab_diff_hashdiff", DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, HashDiffBindReplace),
	                 {{},
	                  {varchar_type},
	                  {varchar_type, varchar_type},
	                  {varchar_type, varchar_type, varchar_type},
	                  // bisection_threshold / bisection_factor (rejected as not implemented)
	                  {varchar_type, varchar_type, varchar_type, bigint_type},
	                  {varchar_type, varchar_type, varchar_type, bigint_type, bigint_type},
	                  {varchar_type, varchar_type, list_type}},
	                 AddHashDiffNamedParameters);

	{
		FunctionDescription desc;
		desc.description = "Computes a row-level diff between two tables using a primary key (VARCHAR or VARCHAR[]), in two phases: it first joins only the keys and a 64-bit hash of the compared columns per row, then reads and compares the full rows of the keys that were added, removed or whose hashes differ. Returns the same columns and differences as diff_joindiff, without unchanged rows. compare_columns := VARCHAR[] limits the comparison to these columns (default: all shared non-key columns). float_precision := INTEGER rounds FLOAT/DOUBLE columns to that many decimal digits before comparing. bisection_threshold and bisection_factor are reserved: they are not implemented and rejected.";
		desc.parameter_names = {"source_table", "target_table", "primary_key", "bisection_threshold", "bisection_factor"};
		desc.examples = {"SELECT * FROM diff_hashdiff('products_v1', 'products_v2', 'product_id');",
		                 "SELECT * FROM diff_hashdiff('products_v1', 'products_v2', ['product_id', 'sku'], "
		                 "compare_columns := ['price']);"};
		desc.categories = {"diff", "data-quality"};

		RegisterTableFunctionSetWithAlias(loader, hashdiff_set, "diff_hashdiff", {std::move(desc)});
	}

	// Register anofox_tab_diff_schema (alias: diff_schema). The overloads with fewer than two
	// positional arguments exist for calls that pass the tables by name.
	TableFunctionSet schema_set("anofox_tab_diff_schema");
	AddDiffOverloads(schema_set, "anofox_tab_diff_schema", DATAZOO_GUARD(ANOFOX_TABULAR_BANNER, SchemaDiffBindReplace),
	                 {{}, {varchar_type}, {varchar_type, varchar_type}}, [](TableFunction &fn) {
		                 duckdb_compat::AddNamedParameter(fn, "source_table", LogicalType(LogicalTypeId::VARCHAR));
		                 duckdb_compat::AddNamedParameter(fn, "target_table", LogicalType(LogicalTypeId::VARCHAR));
	                 });

	{
		FunctionDescription desc;
		desc.description = "Lists the schema drift between two tables: one row per column of either table with its "
		                   "source and target type and the drift (same, added, removed, retyped). Columns match "
		                   "case-insensitively.";
		desc.parameter_names = {"source_table", "target_table"};
		desc.examples = {"SELECT * FROM diff_schema('orders_v1', 'orders_v2');",
		                 "SELECT * FROM diff_schema('orders_v1', 'orders_v2') WHERE drift <> 'same';"};
		desc.categories = {"diff", "data-quality"};

		RegisterTableFunctionSetWithAlias(loader, schema_set, "diff_schema", {std::move(desc)});
	}
}

} // namespace anofox
} // namespace duckdb
