#include "anofox_text_catalogue.hpp"
#include "anofox_text_catalogue_test.hpp"
#include "anofox_text_catalogue_workspace.hpp"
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
#include <string_view>
#include "duckdb/storage/buffer/temporary_file_information.hpp"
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
		if (!TestEmbedder(context, model.GetValue<string>()))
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
unique_ptr<GlobalTableFunctionState> InitScan(ClientContext &context, TableFunctionInitInput &) {
	auto registry = Registry(context);
	std::lock_guard<std::mutex> guard(registry->mutex);
	registry->metrics = std::make_shared<CatalogueMetrics>();
	Value setting;
	duckdb_compat::TryGetContextSetting(context, "anofox_tab_text_catalogue_memory", setting);
	registry->metrics->budget_bytes = CatalogueBudget(context, setting.GetValue<string>());
	registry->metrics_pending = true;
	return make_uniq<CatalogueState>();
}

// A worker holds only one small overlap tile, accounted for in TileAllowance.
void ScoreQueryGroup(const catalogue::Block &block, const std::vector<std::optional<text_embed::Vector>> &tile,
                     const std::vector<text_numbers::TokenSet> &tokens, std::vector<catalogue::TopTwo> &tops,
                     size_t first, size_t stride, std::vector<std::vector<uint32_t>> &overlaps) {
	constexpr auto group = catalogue::Block::QUERY_TILE_ROWS;
	overlaps.resize(group);
	for (size_t start = first; start < tile.size(); start += stride * group) {
		TextInterruptScope::Check();
		const auto count = std::min(group, (tile.size() - 1 - start) / stride + 1);
		for (size_t i = 0; i < count; ++i) {
			const auto r = start + i * stride;
			if (tile[r])
				block.PrepareOverlap(tokens[r], overlaps[i]);
		}
		for (size_t begin = 0; begin < block.count; begin += block.ScoringRows()) {
			if (begin % 256 == 0)
				TextInterruptScope::Check();
			const auto end = std::min(block.count, begin + block.ScoringRows());
			for (size_t i = 0; i < count; ++i) {
				const auto r = start + i * stride;
				if (tile[r])
					block.ScorePreparedRange(tile[r]->data(), tokens[r].size(), overlaps[i], tops[r], begin, end);
			}
		}
	}
}
// A block belongs to exactly one resident worker. Partial distinct-key states
// merge in fixed worker order; the total key/description tie rule is order invariant.
void ScoreResident(const Catalogue &cat, ClientContext &context,
                   const std::vector<std::optional<text_embed::Vector>> &tile,
                   const std::vector<text_numbers::TokenSet> &tokens, std::vector<catalogue::TopTwo> &results) {
	const auto workers = std::min(cat.workers, cat.blocks.size());
	auto partial = catalogue::ParallelMap(
	    workers, cat.workers,
	    [&](size_t worker) {
		    TextInterruptScope scope(&context);
		    std::vector<catalogue::TopTwo> tops(tile.size());
		    std::vector<std::vector<uint32_t>> overlaps;
		    for (size_t b = worker; b < cat.blocks.size(); b += workers)
			    ScoreQueryGroup(*cat.blocks[b], tile, tokens, tops, 0, 1, overlaps);
		    return tops;
	    },
	    cat.work_pool.get());
	for (auto &tops : partial)
		for (size_t r = 0; r < tile.size(); ++r)
			results[r].Merge(tops[r]);
}
OperatorFinalizeResultType FinishScan(ExecutionContext &execution, TableFunctionInput &data, DataChunk &output);
OperatorResultType DrainRequests(ExecutionContext &execution, TableFunctionInput &data, DataChunk &output) {
	auto &local = data.local_state->Cast<CatalogueLocal>();
	// Drain while the source batch is still current. Emitting buffered
	// rows only during operator finalization aliases terminal batch
	// indexes across locals in DuckDB v1.5.6's ordered insert sink.
	if (FinishScan(execution, data, output) == OperatorFinalizeResultType::HAVE_MORE_OUTPUT)
		return OperatorResultType::HAVE_MORE_OUTPUT;
	local.requests.reset();
	local.request_chunk.Destroy();
	local.output_scan = ColumnDataScanState {};
	local.request_row = 0;
	local.scan_started = local.draining = false;
	duckdb_compat::SetChildCardinality(output, 0);
	return OperatorResultType::NEED_MORE_INPUT;
}
OperatorResultType Scan(ExecutionContext &execution, TableFunctionInput &data, DataChunk &input, DataChunk &output) {
	auto &bind = data.bind_data->Cast<CatalogueBind>();
	auto &state = data.global_state->Cast<CatalogueState>();
	auto &local = data.local_state->Cast<CatalogueLocal>();
	TextInterruptScope scope(&execution.client);
	try {
		if (local.draining)
			return DrainRequests(execution, data, output);
		ReferenceRequests(input, output, bind.input_columns);
		bool any = false;
		for (idx_t r = 0; r < input.size(); ++r)
			if (!NullText(input, bind.text_column, r)) {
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
				if (cat->test_embedder)
					cat->test_embedder->published = true;
			}
		}
		if (!cat || (!cat->embedder && !cat->test_embedder))
			return OperatorResultType::NEED_MORE_INPUT;
		{
			catalogue::WorkspaceGuard reservation(cat->workspace_mutex, cat->metrics->workspace);
			ObserveMemory(*cat);
			if (cat->spill && !local.requests) {
				vector<LogicalType> types;
				for (idx_t c = 0; c < bind.input_columns; ++c)
					types.push_back(input.data[c].GetType());
				types.push_back(LogicalTypeId::BLOB);
				types.push_back(LogicalType::LIST(LogicalTypeId::VARCHAR));
				local.requests = std::make_unique<ColumnDataCollection>(execution.client, types);
			}
			for (size_t begin = 0; begin < input.size();) {
				const auto end = TextTileEnd(*cat, input, bind.text_column, begin, bind.numbers), count = end - begin;
				std::vector<std::string> texts;
				texts.reserve(count);
				for (size_t row = begin; row < end; ++row)
					if (!NullText(input, bind.text_column, row))
						texts.emplace_back(BoundedText(input, bind.text_column, row));
				auto started = std::chrono::steady_clock::now();
				auto embeddings = EmbedTexts(*cat, execution.client, texts, text_embed::Kind::Query, cat->query_cache,
				                             cat->query_cache_bytes, cat->budget / 32, local.embedding_calls);
				local.embedding_seconds += Elapsed(started);
				Phase("query_embedding", started);
				std::vector<std::optional<text_embed::Vector>> tile(count);
				std::vector<text_numbers::TokenSet> tokens(count);
				size_t index = 0;
				for (size_t r = 0; r < count; ++r)
					if (!NullText(input, bind.text_column, begin + r)) {
						tile[r] = std::move(embeddings[index]);
						if (bind.numbers)
							tokens[r] = text_numbers::Tokens(texts[index]);
						++index;
					}
				if (cat->spill) {
					// Reference the original payload, including large strings, instead of
					// making an unbudgeted owning staging copy before collection append.
					DataChunk buffered;
					buffered.Initialize(execution.client, local.requests->Types(), count);
					for (idx_t c = 0; c < bind.input_columns; ++c)
						buffered.data[c].Slice(input.data[c], begin, end);
					buffered.SetCardinality(count);
					for (size_t r = 0; r < count; ++r) {
						buffered.SetValue(bind.input_columns, r,
						                  tile[r] ? EmbeddingValue(*tile[r]) : Value(LogicalTypeId::BLOB));
						buffered.SetValue(bind.input_columns + 1, r, TokenValue(tokens[r]));
					}
					local.requests->Append(buffered);
					ObserveSpill(execution.client, *cat);
				} else {
					std::vector<catalogue::TopTwo> results(count);
					started = std::chrono::steady_clock::now();
					ScoreResident(*cat, execution.client, tile, tokens, results);
					local.scoring_seconds += Elapsed(started);
					Phase("scoring", started);
					started = std::chrono::steady_clock::now();
					for (size_t r = 0; r < count; ++r)
						WriteResult(*cat, local, bind, results[r], output, begin + r);
					local.output_seconds += Elapsed(started);
					Phase("output", started);
				}
				begin = end;
			}
			if (!cat->spill) {
				duckdb_compat::SetChildCardinality(output, output.size());
				return OperatorResultType::NEED_MORE_INPUT;
			}
			local.draining = true;
		}
		// Produce the first batch immediately: no empty HAVE_MORE_OUTPUT while
		// an upstream caching operator is flushing its final input chunk.
		return DrainRequests(execution, data, output);
	} catch (const duckdb::Exception &) {
		throw;
	} catch (const std::exception &error) {
		throw InvalidInputException("%s: %s", NAME, InnerMessage(error));
	}
}
size_t DecodedRowBytes(const Catalogue &cat, DataChunk &chunk, idx_t token_column, idx_t row) {
	UnifiedVectorFormat lists, children;
	chunk.data[token_column].ToUnifiedFormat(chunk.size(), lists);
	auto &child = ListVector::GetEntry(chunk.data[token_column]);
	child.ToUnifiedFormat(ListVector::GetListSize(chunk.data[token_column]), children);
	auto entry = UnifiedVectorFormat::GetData<list_entry_t>(lists)[lists.sel->get_index(row)];
	auto strings = UnifiedVectorFormat::GetData<string_t>(children);
	size_t bytes = 1024 + cat.dimension * sizeof(float) + cat.workers * sizeof(catalogue::TopTwo);
	for (size_t i = entry.offset; i < entry.offset + entry.length; ++i)
		bytes += 256 + 4 * strings[children.sel->get_index(i)].GetSize();
	return bytes;
}
OperatorFinalizeResultType FinishScan(ExecutionContext &execution, TableFunctionInput &data, DataChunk &output) {
	auto &bind = data.bind_data->Cast<CatalogueBind>();
	auto &state = data.global_state->Cast<CatalogueState>();
	auto &local = data.local_state->Cast<CatalogueLocal>();
	TextInterruptScope scope(&execution.client);
	try {
		if (!local.requests) {
			duckdb_compat::SetChildCardinality(output, 0);
			ReportTiming(local);
			return OperatorFinalizeResultType::FINISHED;
		}
		auto cat = std::atomic_load(&state.catalogue);
		catalogue::WorkspaceGuard reservation(cat->workspace_mutex, cat->metrics->workspace);
		ObserveMemory(*cat);
		if (!local.scan_started) {
			local.requests->InitializeScan(local.output_scan);
			local.requests->InitializeScanChunk(local.request_chunk);
			local.scan_started = true;
		}
		if (local.request_row == local.request_chunk.size()) {
			if (!local.requests->Scan(local.output_scan, local.request_chunk)) {
				duckdb_compat::SetChildCardinality(output, 0);
				if (!local.draining)
					ReportTiming(local);
				return OperatorFinalizeResultType::FINISHED;
			}
			local.request_row = 0;
		}
		auto &requests = local.request_chunk;
		const auto begin = local.request_row;
		size_t end = begin, used = 0;
		for (; end < requests.size(); ++end) {
			const auto bytes = DecodedRowBytes(*cat, requests, bind.input_columns + 1, end);
			if (bytes > TileAllowance(*cat) - used)
				break;
			used += bytes;
		}
		if (end == begin)
			BudgetError();
		const auto count = end - begin;
		std::vector<std::optional<text_embed::Vector>> tile(count);
		std::vector<text_numbers::TokenSet> tokens(count);
		std::vector<catalogue::TopTwo> results(count);
		// Decode each request exactly once, outside the block loop.
		for (size_t r = 0; r < count; ++r) {
			auto embedding = requests.GetValue(bind.input_columns, begin + r);
			++cat->metrics->request_decodes;
			if (embedding.IsNull())
				continue;
			const auto &bytes = StringValue::Get(embedding);
			if (bytes.size() != cat->dimension * sizeof(float))
				throw InternalException("invalid request embedding size");
			tile[r] = text_embed::Vector(cat->dimension);
			std::memcpy(tile[r]->data(), bytes.data(), bytes.size());
			tokens[r] = ReadTokens(requests.GetValue(bind.input_columns + 1, begin + r));
		}
		++cat->metrics->request_batches;
		size_t blocks = 0;
		auto started = std::chrono::steady_clock::now();
		std::vector<std::vector<std::vector<uint32_t>>> overlap(cat->workers);
		VisitBlocks(*cat, [&](const catalogue::Block &block) {
			++blocks;
			// One decoded immutable block shared by all workers, never reloaded by W.
			catalogue::ParallelMap(
			    std::min(cat->workers, count), cat->workers,
			    [&](size_t worker) {
				    TextInterruptScope scope(&execution.client);
				    ScoreQueryGroup(block, tile, tokens, results, worker, cat->workers, overlap[worker]);
				    return size_t(0);
			    },
			    cat->work_pool.get());
		});
		cat->metrics->block_count = blocks;
		local.scoring_seconds += Elapsed(started);
		Phase("scoring", started);
		ObserveSpill(execution.client, *cat);
		started = std::chrono::steady_clock::now();
		ReferenceRequests(requests, output, bind.input_columns);
		for (idx_t c = 0; c < bind.input_columns; ++c)
			output.data[c].Slice(requests.data[c], begin, end);
		output.SetCardinality(count);
		for (size_t r = 0; r < count; ++r)
			WriteResult(*cat, local, bind, results[r], output, r);
		local.request_row = end;
		local.output_seconds += Elapsed(started);
		Phase("output", started);
		duckdb_compat::SetChildCardinality(output, output.size());
		return OperatorFinalizeResultType::HAVE_MORE_OUTPUT;
	} catch (const duckdb::Exception &) {
		throw;
	} catch (const std::exception &error) {
		throw InvalidInputException("%s: %s", NAME, InnerMessage(error));
	}
}

unique_ptr<FunctionData> BindMetrics(ClientContext &, TableFunctionBindInput &, vector<LogicalType> &types,
                                     duckdb_compat::BindNames &names) {
	names = {"path",
	         "budget_bytes",
	         "block_count",
	         "request_batches",
	         "block_loads",
	         "request_decodes",
	         "peak_block_bytes",
	         "peak_reserved_bytes",
	         "peak_staging_bytes",
	         "source_fetches",
	         "source_chunk_inits",
	         "temp_bytes_peak",
	         "active_holders",
	         "peak_holders"};
	types.push_back(LogicalTypeId::VARCHAR);
	for (size_t i = 1; i < names.size(); ++i)
		types.push_back(LogicalTypeId::UBIGINT);
	return nullptr;
}
struct MetricsScan : GlobalTableFunctionState {
	bool done = false;
};
unique_ptr<GlobalTableFunctionState> InitMetrics(ClientContext &, TableFunctionInitInput &) {
	return make_uniq<MetricsScan>();
}
void ScanMetrics(ClientContext &context, TableFunctionInput &input, DataChunk &output) {
	auto &state = input.global_state->Cast<MetricsScan>();
	if (state.done)
		return;
	state.done = true;
	auto registry = Registry(context);
	std::lock_guard<std::mutex> guard(registry->mutex);
	auto m = registry->metrics;
	if (!m)
		return;
	output.SetCardinality(1);
	output.SetValue(0, 0, Value(m->spill ? "spill" : "resident"));
	const size_t values[] = {m->budget_bytes,
	                         m->block_count,
	                         m->request_batches,
	                         m->block_loads,
	                         m->request_decodes,
	                         m->peak_block_bytes,
	                         m->peak_reserved_bytes,
	                         m->peak_staging_bytes,
	                         m->source_fetches,
	                         m->source_chunk_inits,
	                         m->temp_bytes_peak,
	                         m->workspace.active_holders.load(),
	                         m->workspace.peak_holders.load()};
	for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); ++i)
		output.SetValue(i + 1, 0, Value::UBIGINT(values[i]));
}

} // namespace
void RegisterTextCatalogueFunctions(ExtensionLoader &loader) {
	// Static loading and explicit extension registration may reach this twice.
	// The public entry is registered last, so it marks a complete registration.
	if (loader.TryGetTableFunction("anofox_tab_text_map_to_catalogue"))
		return;
	loader.RegisterFunction(
	    TableFunction("__anofox_text_catalogue_metrics", {}, ScanMetrics, BindMetrics, InitMetrics));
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
	// Do not promise public row order across parallel locals. Buffered rows
	// are drained before advancing each source batch (including on v1.5.6).
	scan.order_preservation_type = OrderPreservationType::NO_ORDER;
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
