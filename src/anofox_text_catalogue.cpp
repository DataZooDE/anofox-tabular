#include "anofox_text_catalogue.hpp"
#include "anofox_text_catalogue_score.hpp"
#include "anofox_text_catalogue_blocks.hpp"
#include "anofox_text_catalogue_parallel.hpp"
#include "duckdb/common/types/column/column_data_collection.hpp"
#include "duckdb/common/types/column/column_data_scan_states.hpp"
#include "duckdb/main/client_context_state.hpp"
#include "duckdb/storage/buffer_manager.hpp"
#include "anofox_duckdb_vectors.hpp"
#include <atomic>
#include <cstring>
#include <chrono>
#include <map>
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
#include "anofox_text_catalogue_storage.inc"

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
			throw BinderException("%s: %s '%s' must have type VARCHAR, got %s", NAME, argument, column.name,
			                      column.type.ToString());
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
	const auto key_expression =
	    cat_columns[id_index].type.id() == LogicalTypeId::VARCHAR ? id_sql + " COLLATE \"binary\"" : id_sql;
	auto distinct_sql = "SELECT DISTINCT " + key_expression + " AS catalogue_key, " + text_sql +
	                    " COLLATE \"binary\" AS catalogue_text FROM " + BuildQueryTableRef(catalogue) + " WHERE " +
	                    text_sql + " IS NOT NULL AND " + id_sql + " IS NOT NULL";
	// The max aggregate is a pipeline barrier: collection is complete before
	// any request can dereference its tiny execution-local handle. Ranking makes
	// the dictionary IDs and description ties independent of collector scheduling.
	auto cat_sql = "SELECT max(handle) AS handle, first(key_template) AS key_template FROM "
	               "__anofox_text_catalogue_collect((SELECT catalogue_key, catalogue_text, "
	               "(dense_rank() OVER (ORDER BY catalogue_key)-1)::INTEGER AS key_id, "
	               "row_number() OVER (ORDER BY catalogue_key, catalogue_text)::UBIGINT AS description_order "
	               "FROM (" +
	               distinct_sql + ")))";
	// v1.5 evaluates table-function constants before overload resolution: the
	// index otherwise becomes INTEGER, which cannot implicitly cast to UBIGINT.
	auto sql = "SELECT * FROM " + std::string(INTERNAL) + "((SELECT " + projection +
	           ", c.handle, c.key_template FROM " + BuildQueryTableRef(source) + " s CROSS JOIN (" + cat_sql +
	           ") c), " + std::to_string(text_index) + "::UBIGINT, " + (numbers ? "true" : "false") + ", " +
	           (minimum.IsNull() ? "NULL::DOUBLE" : minimum.ToSQLString()) + ", " + Literal(model.GetValue<string>()) +
	           ")";
	return ParseSubquery(sql, context, "text_map_to_catalogue: failed to bind mapping");
}

unique_ptr<FunctionData> BindScan(ClientContext &, TableFunctionBindInput &input, vector<LogicalType> &types,
                                  duckdb_compat::BindNames &names) {
	auto data = make_uniq<CatalogueBind>();
	if (input.input_table_types.size() < 3)
		throw BinderException("%s: invalid internal table shape", NAME);
	data->input_columns = input.input_table_types.size() - 2;
	data->text_column = input.inputs[1].GetValue<idx_t>();
	data->numbers = input.inputs[2].GetValue<bool>();
	data->min_score = input.inputs[3];
	data->model = input.inputs[4].GetValue<string>();
	if (data->text_column >= data->input_columns ||
	    input.input_table_types[data->text_column].id() != LogicalTypeId::VARCHAR)
		throw BinderException("%s: invalid internal arguments", NAME);
	for (idx_t i = 0; i < data->input_columns; ++i) {
		types.push_back(input.input_table_types[i]);
		names.push_back(input.input_table_names[i]);
	}
	const auto &key = input.input_table_types.back();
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

OperatorResultType Scan(ExecutionContext &execution, TableFunctionInput &data, DataChunk &input, DataChunk &output) {
	auto &bind = data.bind_data->Cast<CatalogueBind>();
	auto &state = data.global_state->Cast<CatalogueState>();
	auto &local = data.local_state->Cast<CatalogueLocal>();
	TextInterruptScope scope(&execution.client);
	try {
		ReferenceRequests(input, output, bind.input_columns);
		bool any = false;
		for (idx_t r = 0; r < input.size(); ++r)
			if (!input.GetValue(bind.text_column, r).IsNull()) {
				any = true;
				break;
			}
		auto cat = std::atomic_load(&state.catalogue);
		if (!cat && any) {
			auto guard = LockInterruptibly(state.mutex);
			cat = std::atomic_load(&state.catalogue);
			if (!cat) {
				cat = BuildCatalogue(execution.client, bind, input.GetValue(bind.input_columns, 0));
				std::atomic_store(&state.catalogue, cat);
			}
		}
		if (!cat || !cat->embedder)
			return OperatorResultType::NEED_MORE_INPUT;
		if (cat->spill && !local.requests) {
			vector<LogicalType> types;
			for (idx_t c = 0; c < bind.input_columns; ++c)
				types.push_back(input.data[c].GetType());
			types.push_back(LogicalTypeId::BLOB);
			types.push_back(LogicalType::LIST(LogicalTypeId::VARCHAR));
			local.requests = std::make_unique<ColumnDataCollection>(execution.client, types);
		}
		for (idx_t begin = 0; begin < input.size(); begin += 64) {
			auto end = std::min<idx_t>(input.size(), begin + 64);
			std::vector<std::optional<text_embed::Vector>> tile(end - begin);
			std::vector<text_numbers::TokenSet> tile_tokens(end - begin);
			std::vector<catalogue::TopTwo> tile_results(end - begin);
			DataChunk buffered;
			if (cat->spill) {
				buffered.Initialize(execution.client, local.requests->Types(), 64);
				buffered.SetCardinality(end - begin);
			}
            std::vector<std::string> texts;
            for (idx_t row = begin; row < end; ++row) {
                auto value = input.GetValue(bind.text_column, row);
                if (!value.IsNull()) texts.push_back(value.GetValue<string>());
            }
            auto embedding_start = std::chrono::steady_clock::now();
            auto embeddings = EmbedTexts(*cat, execution.client, texts, text_embed::Kind::Query,
                local.query_cache, local.query_cache_bytes, cat->workspace_budget / 8, local.embedding_calls);
            local.embedding_seconds += Elapsed(embedding_start);
            Phase("query_embedding", embedding_start);
            size_t embedding_index = 0;
			for (idx_t row = begin; row < end; ++row) {
				TextInterruptScope::Check();
				auto value = input.GetValue(bind.text_column, row);
				text_numbers::TokenSet tokens;
				std::optional<text_embed::Vector> vector;
				if (!value.IsNull()) {
					auto text = value.GetValue<string>();
					vector = std::move(embeddings[embedding_index++]);
					if (bind.numbers)
						tokens = text_numbers::Tokens(text);
				}
				if (cat->spill) {
					for (idx_t c = 0; c < bind.input_columns; ++c)
						buffered.SetValue(c, row - begin, input.GetValue(c, row));
					buffered.SetValue(bind.input_columns, row - begin,
					                  vector ? EmbeddingValue(*vector)
					                         : Value(buffered.data[bind.input_columns].GetType()));
					buffered.SetValue(bind.input_columns + 1, row - begin, TokenValue(tokens));
				} else {
					tile[row - begin] = std::move(vector);
					tile_tokens[row - begin] = std::move(tokens);
				}
			}
			if (cat->spill)
				local.requests->Append(buffered);
			else {
				auto started = std::chrono::steady_clock::now();
                catalogue::ParallelMap(std::min<size_t>(cat->workers, tile.size()), cat->workers, [&](size_t worker) {
                    TextInterruptScope scope(&execution.client);
                    for (auto &block : cat->blocks)
                        for (size_t r = worker; r < tile.size(); r += cat->workers)
                            if (tile[r]) block->Score(tile[r]->data(), tile_tokens[r], tile_results[r]);
                    return size_t(0);
                }, cat->work_pool.get());
				local.scoring_seconds += Elapsed(started);
			Phase("scoring", started);
				auto output_start = std::chrono::steady_clock::now();
				for (size_t r = 0; r < tile.size(); ++r)
					WriteResult(*cat, bind, tile_results[r], output, begin + r);
				local.output_seconds += Elapsed(output_start);
				Phase("output", output_start);
			}
		}
		if (cat->spill)
			output.SetCardinality(0);
		duckdb_compat::SetChildCardinality(output, output.size());
		return OperatorResultType::NEED_MORE_INPUT;
	} catch (const duckdb::Exception &) {
		throw;
	} catch (const std::exception &error) {
		throw InvalidInputException("%s: %s", NAME, InnerMessage(error));
	}
}
OperatorFinalizeResultType FinishScan(ExecutionContext &execution, TableFunctionInput &data, DataChunk &output) {
	auto &bind = data.bind_data->Cast<CatalogueBind>();
	auto &state = data.global_state->Cast<CatalogueState>();
	auto &local = data.local_state->Cast<CatalogueLocal>();
	TextInterruptScope scope(&execution.client);
	try {
		if (!local.requests) {
			ReportTiming(local);
			return OperatorFinalizeResultType::FINISHED;
		}
		auto cat = std::atomic_load(&state.catalogue);
		if (!local.scored) {
			auto started = std::chrono::steady_clock::now();
			local.results.resize(local.requests->Count());
            catalogue::ParallelMap(cat->workers, cat->workers, [&](size_t worker) {
                TextInterruptScope scope(&execution.client);
                const size_t first = local.requests->Count() * worker / cat->workers;
                const size_t last = local.requests->Count() * (worker + 1) / cat->workers;
                VisitBlocks(*cat, [&](const catalogue::Block &block) {
                    ColumnDataScanState scan;
                    local.requests->InitializeScan(scan);
                    DataChunk requests;
                    local.requests->InitializeScanChunk(requests);
                    size_t index = 0;
                    while (local.requests->Scan(scan, requests)) {
                        text_embed::Vector vector(cat->dimension);
                        for (idx_t r = 0; r < requests.size(); ++r, ++index) {
                            if (index < first || index >= last) continue;
                            auto embedding = requests.GetValue(bind.input_columns, r);
                            if (embedding.IsNull()) continue;
                            auto bytes = StringValue::Get(embedding);
                            if (bytes.size() != vector.size() * sizeof(float)) throw InternalException("invalid request embedding size");
                            std::memcpy(vector.data(), bytes.data(), bytes.size());
                            auto tokens = ReadTokens(requests.GetValue(bind.input_columns + 1, r));
                            block.Score(vector.data(), tokens, local.results[index]);
                        }
                    }
                });
                return size_t(0);
            }, cat->work_pool.get());
			local.scoring_seconds += Elapsed(started);
			Phase("scoring", started);
			local.requests->InitializeScan(local.output_scan);
			local.scored = true;
		}
		DataChunk requests;
		local.requests->InitializeScanChunk(requests);
		if (!local.requests->Scan(local.output_scan, requests)) {
			ReportTiming(local);
			return OperatorFinalizeResultType::FINISHED;
		}
		auto output_start = std::chrono::steady_clock::now();
		ReferenceRequests(requests, output, bind.input_columns);
		for (idx_t r = 0; r < requests.size(); ++r)
			WriteResult(*cat, bind, local.results[local.output_row++], output, r);
		local.output_seconds += Elapsed(output_start);
		Phase("output", output_start);
		duckdb_compat::SetChildCardinality(output, output.size());
		return OperatorFinalizeResultType::HAVE_MORE_OUTPUT;
	} catch (const duckdb::Exception &) {
		throw;
	} catch (const std::exception &error) {
		throw InvalidInputException("%s: %s", NAME, InnerMessage(error));
	}
}

} // namespace
void RegisterTextCatalogueFunctions(ExtensionLoader &loader) {
	auto &config = DBConfig::GetConfig(loader.GetDatabaseInstance());
	config.AddExtensionOption("anofox_tab_text_catalogue_memory",
	                          "Catalogue scoring memory budget: size or percentage of memory_limit",
	                          LogicalTypeId::VARCHAR, Value("25%"), SetCatalogueBudget);
	TableFunction collect("__anofox_text_catalogue_collect", {LogicalTypeId::TABLE}, nullptr, BindCollect, InitCollect);
	collect.in_out_function = Collect;
	loader.RegisterFunction(collect);
	TableFunction scan(duckdb_compat::FunctionName(INTERNAL),
	                   {LogicalTypeId::TABLE, LogicalTypeId::UBIGINT, LogicalTypeId::BOOLEAN, LogicalTypeId::DOUBLE,
	                    LogicalTypeId::VARCHAR},
	                   nullptr, BindScan, InitScan);
	scan.in_out_function = Scan;
	scan.init_local = InitLocal;
	scan.in_out_function_final = FinishScan;
	loader.RegisterFunction(scan);
	TableFunction function("anofox_tab_text_map_to_catalogue", vector<LogicalType>(5, LogicalTypeId::VARCHAR), nullptr);
	function.bind_replace = Replace;
	duckdb_compat::AddNamedParameter(function, "min_score", LogicalTypeId::DOUBLE);
	duckdb_compat::AddNamedParameter(function, "numbers", LogicalTypeId::BOOLEAN);
	duckdb_compat::AddNamedParameter(function, "embed_model", LogicalTypeId::VARCHAR);
	FunctionDescription description;
	description.parameter_names = {"table", "text_column", "catalogue", "catalogue_id_column", "catalogue_text_column"};
	description.description =
	    "Map every input row to distinct catalogue keys using embedding cosine plus optional "
	    "normalized number Tversky (weight .75, catalogue-only penalty .25). No calibrated rejection threshold.";
	RegisterTableFunctionWithAlias(loader, function, NAME, {std::move(description)});
}
} // namespace anofox
} // namespace duckdb
