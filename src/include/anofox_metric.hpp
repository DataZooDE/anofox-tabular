#pragma once

#include "duckdb.hpp"
#include "duckdb/common/types/data_chunk.hpp"
#include "duckdb/common/types/vector.hpp"
#include "duckdb/function/table_function.hpp"
#include "duckdb/main/extension/extension_loader.hpp"
#include "duckdb/parser/parsed_data/create_function_info.hpp"

#include <utility>
#include <vector>

namespace duckdb {
namespace anofox {

void RegisterMetricFunctions(ExtensionLoader &loader);

//===--------------------------------------------------------------------===//
// Shared parts of the anomaly functions
//===--------------------------------------------------------------------===//
//
// Each anomaly function exists twice:
// - <name>_query((SELECT ...), columns, ...) is a table in-out function: it collects the rows of
//   its input query, fits the model in the finalize step and emits the result;
// - <name>('table', columns, ...) is a bind_replace function that validates its arguments and
//   calls <name>_query on the table. It reads the table in the caller's own query, so TEMP
//   tables, uncommitted changes, views and files all work.
// DuckDB does not allow overloads with a TABLE and with a VARCHAR parameter under one name.
namespace anomaly {

//! A parameter of an anomaly function
struct Parameter {
	string name;
	LogicalType type;
};

//! Position of a parameter that can be passed by name only
static constexpr idx_t NAMED_ONLY = DConstants::INVALID_INDEX;

//! The value of an optional parameter, passed at `position` or by name; nullptr when it is absent or
//! NULL (the caller then applies the default)
const Value *FindOption(const TableFunctionBindInput &input, idx_t position, const string &name);

template <class T>
T OptionOr(const TableFunctionBindInput &input, idx_t position, const string &name, T default_value) {
	auto value = FindOption(input, position, name);
	return value ? value->GetValue<T>() : default_value;
}

//! The column names of argument `index`: a comma-separated VARCHAR (ParseCommaSeparatedColumns) or a
//! LIST(VARCHAR), whose entries are taken as they are. At least one column is required.
vector<string> ParseColumnNamesArgument(const TableFunctionBindInput &input, idx_t index, const string &function_name,
                                        const string &argument_name);

//! The columns of the relation an anomaly function analyzes
struct InputSchema {
	vector<string> names;
	vector<LogicalType> types;

	//! The input query of a *_query function
	static InputSchema FromQuery(const TableFunctionBindInput &input);
	//! The table, view or file `table_name` as the caller's context sees it
	static InputSchema FromTable(ClientContext &context, const string &function_name, const string &table_name);
};

//! VARCHAR and ENUM columns are categorical features
bool IsCategoricalType(const LogicalType &type);

//! The positions of the feature columns `requested` in `schema` (case-insensitive). Unknown or
//! repeated columns are an error, and so are columns that are neither numeric (BOOLEAN counts as
//! 0/1) nor, with allow_categorical, categorical.
vector<idx_t> ResolveFeatureColumns(const string &function_name, const string &table_name, const InputSchema &schema,
                                    const vector<string> &requested, bool allow_categorical);

//! Reads the feature columns of the input chunks of a *_query function as DOUBLE (numeric) or
//! VARCHAR (categorical); only columns of another type are cast.
class FeatureReader {
public:
	FeatureReader(ClientContext &context, const vector<idx_t> &columns, const std::vector<bool> &is_categorical);

	void Load(DataChunk &input);
	bool HasNull(idx_t row) const {
		for (auto &format : formats_) {
			if (!format.validity.RowIsValid(format.sel->get_index(row))) {
				return true;
			}
		}
		return false;
	}
	double Number(idx_t feature, idx_t row) const {
		auto &format = formats_[feature];
		return UnifiedVectorFormat::GetData<double>(format)[format.sel->get_index(row)];
	}
	string Text(idx_t feature, idx_t row) const {
		auto &format = formats_[feature];
		return UnifiedVectorFormat::GetData<string_t>(format)[format.sel->get_index(row)].GetString();
	}

private:
	vector<idx_t> columns_;
	DataChunk cast_chunk_;
	std::vector<UnifiedVectorFormat> formats_;
};

//! The model of a *_query function is fitted once all rows are collected. DuckDB runs an input made
//! of several pipelines (UNION ALL, RIGHT and FULL joins) one after the other through the same
//! operator and finalizes it after each, so rows can arrive after the fit: an error, because the
//! result would silently cover a part of the input only.
void RejectRowsAfterFit(const string &function_name, bool fitted, const DataChunk &input);

//! Threads the model of a *_query function may use
size_t ModelThreads(ClientContext &context);

//! SQL literals for the generated *_query calls; they evaluate to exactly the given value
string VarcharSQL(const string &value);
string VarcharListSQL(const vector<string> &values);
string BigintSQL(int64_t value);
string DoubleSQL(double value);

//! The replacement of a table-name function: a call of its *_query function on `input_columns` of
//! `table_name` (repeated columns are read once), with the columns argument and the named
//! parameters (name, SQL) given.
unique_ptr<TableRef> CallQueryFunction(ClientContext &context, const string &function_name, const string &table_name,
                                       const vector<string> &input_columns, const string &columns_sql,
                                       const vector<std::pair<string, string>> &options);

//! Register the table-name function anofox_tab_<name> (alias <name>). `parameters` are positional and
//! optional from min_arity on: there is one overload per arity, and each overload takes the
//! parameters that are not among its positional ones by name, next to `named_only`.
void RegisterTableNameFunction(ExtensionLoader &loader, const string &name, const vector<Parameter> &parameters,
                               idx_t min_arity, const vector<Parameter> &named_only,
                               table_function_bind_replace_t bind_replace, FunctionDescription description);

//! Register the in-out function anofox_tab_<name>_query (alias <name>_query) with the positional
//! parameters input_table and `columns`; all others are named.
void RegisterQueryFunction(ExtensionLoader &loader, const string &name, const Parameter &columns,
                           const vector<Parameter> &named, table_function_bind_t bind,
                           table_function_init_global_t init, table_in_out_function_t collect,
                           table_in_out_function_final_t finalize, FunctionDescription description);

} // namespace anomaly

} // namespace anofox
} // namespace duckdb
