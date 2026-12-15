#include "anofox_text_catalogue.hpp"
#include "anofox_text_catalogue_score.hpp"
#include "anofox_text_embed_load.hpp"
#include "anofox_text_numbers.hpp"
#include "anofox_function_alias.hpp"
#include "anofox_sql_utils.hpp"
#include "anofox_trace.hpp"
#include "duckdb/execution/execution_context.hpp"
#include <algorithm>
#include <cmath>

namespace duckdb {
namespace anofox {
namespace {
constexpr const char *NAME = "text_map_to_catalogue";
constexpr const char *INTERNAL = "__anofox_text_catalogue_scan";
const std::vector<std::string> MATCH_NAMES = {
    "match_id",           "match_text",           "match_score",          "match_score_method",
    "match_runner_up_id", "match_runner_up_text", "match_runner_up_score"};

struct CatalogueBind : TableFunctionData {
	idx_t text_column = 0, input_columns = 0;
	bool numbers = true;
	Value min_score;
	std::string model;
};
struct Candidate {
	Value id;
	std::string text;
	text_numbers::TokenSet numbers;
	text_embed::Vector embedding;
};
struct CatalogueState : GlobalTableFunctionState {
	// One state per execution (not per bind or prepared statement). Input remains streaming.
	std::mutex mutex;
	bool initialized = false;
	std::vector<Candidate> candidates;
	std::vector<std::pair<size_t, size_t>> groups;
	std::shared_ptr<text_embed::Embedder> embedder;
};

std::string Literal(const std::string &s) {
	return "'" + EscapeSqlStringLiteral(s) + "'";
}

std::string InnerMessage(const std::exception &error) {
	std::string message = error.what();
	for (const std::string prefix : {"text_embed: ", "unigram_tokenizer: ", "text: "}) {
		if (message.rfind(prefix, 0) == 0)
			message.erase(0, prefix.size());
	}
	return message;
}

unique_ptr<TableRef> Replace(ClientContext &context, TableFunctionBindInput &input) {
	auto source = RequireNameArgument(input, 0, NAME, "table");
	auto text = RequireNameArgument(input, 1, NAME, "text_column");
	auto catalogue = RequireNameArgument(input, 2, NAME, "catalogue");
	auto id = RequireNameArgument(input, 3, NAME, "catalogue_id_column");
	auto description = RequireNameArgument(input, 4, NAME, "catalogue_text_column");
	auto source_columns = RequireRelationColumns(context, NAME, source, {}, true);
	auto cat_columns = RequireRelationColumns(context, NAME, catalogue, {}, true);
	auto resolve = [&](const vector<ResolvedColumn> &columns, const std::string &table, const std::string &column) {
		vector<string> names;
		for (auto &c : columns)
			names.push_back(c.name);
		return MatchColumnNames(NAME, table, names, {column})[0];
	};
	auto text_index = resolve(source_columns, source, text);
	auto id_index = resolve(cat_columns, catalogue, id);
	auto description_index = resolve(cat_columns, catalogue, description);
	auto require_text = [&](const ResolvedColumn &column, const char *argument) {
		if (column.type.id() != LogicalTypeId::VARCHAR)
			throw BinderException("%s: %s '%s' must have type VARCHAR, got %s", NAME, argument,
			                      column.name, column.type.ToString());
	};
	require_text(source_columns[text_index], "text_column");
	require_text(cat_columns[description_index], "catalogue_text_column");
	for (auto &column : source_columns) {
		for (auto &reserved : MATCH_NAMES) {
			if (StringUtil::CIEquals(column.name, reserved))
				throw BinderException("%s: input column '%s' conflicts with a match output; rename it in a view", NAME,
				                      column.name);
		}
	}
	bool numbers = true;
	Value minimum(LogicalTypeId::DOUBLE), model;
	duckdb_compat::TryGetContextSetting(context, "anofox_tab_text_embed_model", model);
	for (auto &option : input.named_parameters) {
		auto name = duckdb_compat::Str(option.first);
		auto &value = option.second;
		if (name == "numbers") {
			if (value.IsNull())
				throw BinderException("%s: numbers must not be NULL", NAME);
			numbers = value.GetValue<bool>();
		} else if (name == "min_score") {
			ValidateFiniteDouble(value, NAME, name);
			minimum = value;
		} else if (name == "embed_model" && !value.IsNull())
			model = value;
	}
	try {
		text_embed::GetModelSpec(model.GetValue<string>());
	} catch (const std::exception &e) {
		throw BinderException("%s: embed_model: %s", NAME, InnerMessage(e));
	}
	// The aggregate is a single catalogue value even when there are no catalogue rows.
	// Both relations are bound and scanned in the caller's transaction; no sibling connection.
	// Positional generated names avoid collisions with every user column (including __anofox_*).
	std::string projection;
	for (idx_t i = 0; i < source_columns.size(); ++i) {
		if (i)
			projection += ",";
		projection +=
		    "s." + QuoteSqlIdentifier(source_columns[i].name) + " AS " + QuoteSqlIdentifier(source_columns[i].name);
	}
	const auto id_sql = QuoteSqlIdentifier(cat_columns[id_index].name);
	const auto text_sql = QuoteSqlIdentifier(cat_columns[description_index].name);
	// A VARCHAR cast alone preserves collation in DuckDB. Override it explicitly
	// before DISTINCT, and retain that byte ordering in the aggregate as in Value.
	const auto key_expression = cat_columns[id_index].type.id() == LogicalTypeId::VARCHAR
	                                ? id_sql + " COLLATE \"binary\"" : id_sql;
	auto cat_sql = "SELECT list(struct_pack(id := catalogue_key, text := catalogue_text) "
	               "ORDER BY catalogue_key, catalogue_text) AS items FROM (SELECT DISTINCT " +
	               key_expression + " AS catalogue_key, " + text_sql +
	               " COLLATE \"binary\" AS catalogue_text FROM " + BuildQueryTableRef(catalogue) +
	               " WHERE " + text_sql + " IS NOT NULL AND " + id_sql + " IS NOT NULL)";
	// v1.5 evaluates table-function constants before overload resolution: the
	// index otherwise becomes INTEGER, which cannot implicitly cast to UBIGINT.
	auto sql = "SELECT * FROM " + std::string(INTERNAL) + "((SELECT " + projection + ", c.items FROM " +
	           BuildQueryTableRef(source) + " s CROSS JOIN (" + cat_sql + ") c), " + std::to_string(text_index) + "::UBIGINT, " +
	           (numbers ? "true" : "false") + ", " + (minimum.IsNull() ? "NULL::DOUBLE" : minimum.ToSQLString()) +
	           ", " + Literal(model.GetValue<string>()) + ")";
	return ParseSubquery(sql, context, "text_map_to_catalogue: failed to bind mapping");
}

unique_ptr<FunctionData> BindScan(ClientContext &, TableFunctionBindInput &input, vector<LogicalType> &types,
                                  duckdb_compat::BindNames &names) {
	auto data = make_uniq<CatalogueBind>();
	if (input.input_table_types.size() < 2)
		throw BinderException("%s: invalid internal table shape", NAME);
	data->input_columns = input.input_table_types.size() - 1;
	data->text_column = input.inputs[1].GetValue<idx_t>();
	data->numbers = input.inputs[2].GetValue<bool>();
	data->min_score = input.inputs[3];
	data->model = input.inputs[4].GetValue<string>();
	const auto &list = input.input_table_types.back();
	if (data->text_column >= data->input_columns ||
	    input.input_table_types[data->text_column].id() != LogicalTypeId::VARCHAR || list.id() != LogicalTypeId::LIST)
		throw BinderException("%s: invalid internal arguments", NAME);
	const auto &item = ListType::GetChildType(list);
	if (item.id() != LogicalTypeId::STRUCT || StructType::GetChildCount(item) != 2 ||
	    StructType::GetChildType(item, 1).id() != LogicalTypeId::VARCHAR)
		throw BinderException("%s: invalid internal catalogue shape", NAME);
	for (idx_t i = 0; i < data->input_columns; ++i) {
		types.push_back(input.input_table_types[i]);
		names.push_back(input.input_table_names[i]);
	}
	const auto &key = StructType::GetChildType(item, 0);
	for (const auto &type :
	     vector<LogicalType> {key, LogicalTypeId::VARCHAR, LogicalTypeId::DOUBLE, LogicalTypeId::VARCHAR, key,
	                          LogicalTypeId::VARCHAR, LogicalTypeId::DOUBLE})
		types.push_back(type);
	for (const auto &name : MATCH_NAMES)
		names.emplace_back(name);
	return std::move(data);
}
unique_ptr<GlobalTableFunctionState> InitScan(ClientContext &, TableFunctionInitInput &) {
	return make_uniq<CatalogueState>();
}
void Initialize(ClientContext &context, CatalogueState &state, const CatalogueBind &bind, const Value &items) {
	if (state.initialized)
		return;
	if (!items.IsNull()) {
		size_t descriptions = 0;
		for (const auto &item : ListValue::GetChildren(items)) {
			if (descriptions++ % 256 == 0)
				TextInterruptScope::Check();
			const auto &fields = StructValue::GetChildren(item);
			if (fields[0].IsNull() || fields[1].IsNull())
				continue;
			Candidate candidate;
			candidate.id = fields[0];
			candidate.text = fields[1].GetValue<string>();
			if (bind.numbers)
				candidate.numbers = text_numbers::Tokens(candidate.text);
			state.candidates.push_back(std::move(candidate));
		}
	}
	// Also enforce ordering for direct internal calls; Value compares IDs in their original type.
	std::sort(state.candidates.begin(), state.candidates.end(),
	          [](const Candidate &a, const Candidate &b) { return a.id == b.id ? a.text < b.text : a.id < b.id; });
	for (size_t begin = 0; begin < state.candidates.size();) {
		size_t end = begin + 1;
		while (end < state.candidates.size() && state.candidates[begin].id == state.candidates[end].id)
			++end;
		state.groups.emplace_back(begin, end);
		begin = end;
	}
	if (!state.candidates.empty()) {
		state.embedder = text_embed::LoadEmbedder(context, bind.model);
		for (size_t begin = 0; begin < state.candidates.size(); begin += STANDARD_VECTOR_SIZE) {
			TextInterruptScope::Check();
			const auto end = std::min(state.candidates.size(), begin + STANDARD_VECTOR_SIZE);
			std::vector<std::optional<std::string>> texts;
			for (size_t i = begin; i < end; ++i)
				texts.emplace_back(state.candidates[i].text);
			auto vectors = state.embedder->Embed(texts, text_embed::Kind::Passage);
			for (size_t i = begin; i < end; ++i)
				state.candidates[i].embedding = std::move(*vectors[i - begin]);
		}
	}
	state.initialized = true;
	AnofoxTrace(AnofoxLogLevel::Debug, "text_map_to_catalogue: embedded " + std::to_string(state.candidates.size()) +
	                                       " descriptions for " + std::to_string(state.groups.size()) +
	                                       " distinct keys using " + bind.model);
}

struct Rank {
	size_t group, row;
	double score;
};
OperatorResultType Scan(ExecutionContext &execution, TableFunctionInput &data, DataChunk &input, DataChunk &output) {
	auto &bind = data.bind_data->Cast<CatalogueBind>();
	auto &state = data.global_state->Cast<CatalogueState>();
	TextInterruptScope scope(&execution.client);
	// 1.5 table-in/out operators can have concurrent callers; protect per-execution setup and output work.
	auto guard = LockInterruptibly(state.mutex);
	try {
		for (idx_t column = 0; column < bind.input_columns; ++column)
			output.data[column].Reference(input.data[column]);
		for (idx_t row = 0; row < input.size(); ++row)
			for (idx_t col = bind.input_columns; col < output.ColumnCount(); ++col)
				output.SetValue(col, row, Value(output.data[col].GetType()));
		std::vector<std::optional<std::string>> texts;
		bool any = false;
		for (idx_t row = 0; row < input.size(); ++row) {
			auto text = input.GetValue(bind.text_column, row);
			if (text.IsNull())
				texts.emplace_back(std::nullopt);
			else {
				texts.emplace_back(text.GetValue<string>());
				any = true;
			}
		}
		if (any) {
			Initialize(execution.client, state, bind, input.GetValue(bind.input_columns, 0));
			if (!state.candidates.empty()) {
				auto vectors = state.embedder->Embed(texts, text_embed::Kind::Query);
				for (idx_t row = 0; row < input.size(); ++row) {
					TextInterruptScope::Check();
					if (!vectors[row])
						continue;
					const auto tokens = bind.numbers ? text_numbers::Tokens(*texts[row]) : text_numbers::TokenSet {};
					// Full-catalogue final-score ranking: no cosine-only pruning. Catalogue
					// token sets are precomputed, and an empty query set contributes zero.
					Rank best {0, 0, -2}, second {0, 0, -2};
					for (size_t g = 0; g < state.groups.size(); ++g) {
						const auto group = state.groups[g];
						Rank group_best {g, group.first, -2};
						for (size_t c = group.first; c < group.second; ++c) {
							if (c % 256 == 0)
								TextInterruptScope::Check();
							auto score = CatalogueDotScore(*vectors[row], state.candidates[c].embedding);
							if (!tokens.empty())
								score += 0.75 * text_numbers::Tversky(tokens, state.candidates[c].numbers);
							// Descriptions and groups are ordered by text/key. Strict > keeps
							// the smaller text/key on ties without sorting all scores.
							if (score > group_best.score)
								group_best = {g, c, score};
						}
						if (group_best.score > best.score) {
							second = best;
							best = group_best;
						} else if (group_best.score > second.score)
							second = group_best;
					}
					const auto offset = bind.input_columns;
					const auto &candidate = state.candidates[best.row];
					if (bind.min_score.IsNull() || best.score >= bind.min_score.GetValue<double>())
						output.SetValue(offset, row, candidate.id);
					output.SetValue(offset + 1, row, Value(candidate.text));
					output.SetValue(offset + 2, row, Value::DOUBLE(best.score));
					output.SetValue(offset + 3, row, Value(bind.numbers ? "embedding+numbers" : "embedding"));
					if (state.groups.size() > 1) {
						const auto &runner = state.candidates[second.row];
						output.SetValue(offset + 4, row, runner.id);
						output.SetValue(offset + 5, row, Value(runner.text));
						output.SetValue(offset + 6, row, Value::DOUBLE(second.score));
					}
				}
			}
		}
		duckdb_compat::SetChildCardinality(output, input.size());
		return OperatorResultType::NEED_MORE_INPUT;
	} catch (const duckdb::Exception &) {
		throw;
	} catch (const std::exception &e) {
		throw InvalidInputException("%s: %s", NAME, InnerMessage(e));
	}
}
} // namespace
void RegisterTextCatalogueFunctions(ExtensionLoader &loader) {
	TableFunction scan(duckdb_compat::FunctionName(INTERNAL),
	                   {LogicalTypeId::TABLE, LogicalTypeId::UBIGINT, LogicalTypeId::BOOLEAN, LogicalTypeId::DOUBLE,
	                    LogicalTypeId::VARCHAR},
	                   nullptr, BindScan, InitScan);
	scan.in_out_function = Scan;
	loader.RegisterFunction(scan);
	TableFunction function("anofox_tab_text_map_to_catalogue", vector<LogicalType>(5, LogicalTypeId::VARCHAR), nullptr);
	function.bind_replace = Replace;
	duckdb_compat::AddNamedParameter(function, "min_score", LogicalTypeId::DOUBLE);
	duckdb_compat::AddNamedParameter(function, "numbers", LogicalTypeId::BOOLEAN);
	duckdb_compat::AddNamedParameter(function, "embed_model", LogicalTypeId::VARCHAR);
	FunctionDescription description;
	description.parameter_names = {"table", "text_column", "catalogue", "catalogue_id_column", "catalogue_text_column"};
	description.description = "Map every input row to distinct catalogue keys using embedding cosine plus optional "
	                          "normalized number Tversky (weight .75, catalogue-only penalty .25). No calibrated rejection threshold.";
	RegisterTableFunctionWithAlias(loader, function, NAME, {std::move(description)});
}
} // namespace anofox
} // namespace duckdb
