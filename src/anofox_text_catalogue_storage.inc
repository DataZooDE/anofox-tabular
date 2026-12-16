// Included inside the catalogue implementation's private namespace.
double Elapsed(std::chrono::steady_clock::time_point start) {
	return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}
struct CatalogueStore {
	explicit CatalogueStore(ClientContext &context, vector<LogicalType> types) : rows(context, std::move(types)) {
	}
	ColumnDataCollection rows;
	std::mutex mutex;
};
struct CatalogueRegistry : ClientContextState {
	std::mutex mutex;
	uint64_t next = 1;
	std::map<uint64_t, std::shared_ptr<CatalogueStore>> stores;
	void QueryEnd() override {
		std::lock_guard<std::mutex> guard(mutex);
		stores.clear();
	}
};
auto Registry(ClientContext &context) {
	return context.registered_state->GetOrCreate<CatalogueRegistry>("anofox_text_catalogue_execution");
}
struct CollectBind : TableFunctionData {
	vector<LogicalType> types;
};
struct CollectState : GlobalTableFunctionState {
	uint64_t handle;
	std::shared_ptr<CatalogueStore> store;
};
unique_ptr<FunctionData> BindCollect(ClientContext &, TableFunctionBindInput &input, vector<LogicalType> &types,
                                     duckdb_compat::BindNames &names) {
	if (input.input_table_types.size() != 4)
		throw BinderException("text_map_to_catalogue: invalid collector input");
	auto bind = make_uniq<CollectBind>();
	bind->types = input.input_table_types;
	types = {LogicalTypeId::UBIGINT, input.input_table_types[0]};
	names.emplace_back("handle");
	names.emplace_back("key_template");
	return std::move(bind);
}
unique_ptr<GlobalTableFunctionState> InitCollect(ClientContext &context, TableFunctionInitInput &input) {
	auto state = make_uniq<CollectState>();
	state->store = std::make_shared<CatalogueStore>(context, input.bind_data->Cast<CollectBind>().types);
	auto registry = Registry(context);
	std::lock_guard<std::mutex> guard(registry->mutex);
	state->handle = registry->next++;
	registry->stores.emplace(state->handle, state->store);
	return std::move(state);
}
OperatorResultType Collect(ExecutionContext &execution, TableFunctionInput &data, DataChunk &input, DataChunk &output) {
	TextInterruptScope scope(&execution.client);
	auto &state = data.global_state->Cast<CollectState>();
	auto guard = LockInterruptibly(state.store->mutex);
	state.store->rows.Append(input);
	output.SetCardinality(1);
	output.SetValue(0, 0, Value::UBIGINT(state.handle));
	output.SetValue(1, 0, input.GetValue(0, 0));
	return OperatorResultType::NEED_MORE_INPUT;
}
size_t CatalogueBudget(ClientContext &context, const std::string &value) {
	try {
		if (!value.empty() && value.back() == '%') {
			size_t end;
			auto fraction = std::stod(value.substr(0, value.size() - 1), &end);
			if (end != value.size() - 1 || !std::isfinite(fraction) || fraction <= 0 || fraction > 100)
				throw std::invalid_argument("percentage must be greater than zero and at most 100");
			return size_t(BufferManager::GetBufferManager(context).GetMaxMemory() *
			              (static_cast<long double>(fraction) / 100));
		}
		auto bytes = duckdb_compat::MemoryLimitBytes(value);
		if (!bytes || bytes == NumericLimits<idx_t>::Maximum())
			throw std::invalid_argument("use a positive finite size");
		return bytes;
	} catch (const std::exception &) {
		throw InvalidInputException(
		    "anofox_tab_text_catalogue_memory: expected a positive size such as '2GB' or a percentage in (0,100]");
	}
}
void SetCatalogueBudget(ClientContext &context, SetScope, Value &value) {
	if (value.IsNull())
		throw InvalidInputException("anofox_tab_text_catalogue_memory must not be NULL");
	CatalogueBudget(context, value.GetValue<string>());
}
struct Catalogue {
	size_t budget = 0, dimension = 0, block_rows = 0, workspace_budget = 0, workers = 1;
	bool spill = false;
	std::shared_ptr<catalogue::WorkPool> work_pool;
	std::shared_ptr<CatalogueStore> source;
	std::vector<uint64_t> source_offsets;
	std::shared_ptr<text_embed::Embedder> embedder;
	std::shared_ptr<ColumnDataCollection> vectors;
	std::vector<std::shared_ptr<const catalogue::Block>> blocks;
};
struct CatalogueState : GlobalTableFunctionState {
	std::mutex mutex;
	std::shared_ptr<const Catalogue> catalogue;
	idx_t MaxThreads() const override {
		return MAX_THREADS;
	}
};
struct CatalogueLocal : LocalTableFunctionState {
	std::unique_ptr<ColumnDataCollection> requests;
	std::vector<catalogue::TopTwo> results;
	ColumnDataScanState output_scan;
	bool scored = false;
	size_t output_row = 0;
	double embedding_seconds = 0, scoring_seconds = 0, output_seconds = 0;
	size_t embedding_calls = 0;
	bool reported = false;
	std::map<std::string, text_embed::Vector> query_cache;
	size_t query_cache_bytes = 0;
};
void ReportTiming(CatalogueLocal &state) {
	if (state.reported)
		return;
	state.reported = true;
	AnofoxTrace(AnofoxLogLevel::Info,
	            "text_map_to_catalogue: query_embedding_seconds=" + std::to_string(state.embedding_seconds) +
	                "; scoring_worker_seconds=" + std::to_string(state.scoring_seconds) + "; output_worker_seconds=" + std::to_string(state.output_seconds) +
	                "; query_embedding_calls=" + std::to_string(state.embedding_calls));
}
unique_ptr<LocalTableFunctionState> InitLocal(ExecutionContext &, TableFunctionInitInput &,
                                              GlobalTableFunctionState *) {
	return make_uniq<CatalogueLocal>();
}
Value EmbeddingValue(const text_embed::Vector &embedding) {
	return Value::BLOB(reinterpret_cast<const_data_ptr_t>(embedding.data()), embedding.size() * sizeof(float));
}
text_numbers::TokenSet ReadTokens(const Value &list) {
	text_numbers::TokenSet tokens;
	for (auto &value : ListValue::GetChildren(list))
		tokens.insert(value.GetValue<string>());
	return tokens;
}
Value TokenValue(const text_numbers::TokenSet &tokens) {
	vector<Value> values;
	for (auto &token : tokens)
		values.emplace_back(token);
	return Value::LIST(LogicalTypeId::VARCHAR, std::move(values));
}
// Inspect buffer-managed token strings without copying them into heap sets.
// This conservative bound includes transient sets, CSR construction and vector slack.
size_t FittingBlockRows(DataChunk &chunk, size_t begin, size_t count, size_t dimension, size_t budget) {
	UnifiedVectorFormat lists, children;
	chunk.data[4].ToUnifiedFormat(chunk.size(), lists);
	auto &child = ListVector::GetEntry(chunk.data[4]);
	child.ToUnifiedFormat(ListVector::GetListSize(chunk.data[4]), children);
	auto entries = UnifiedVectorFormat::GetData<list_entry_t>(lists);
	auto strings = UnifiedVectorFormat::GetData<string_t>(children);
	for (;;) {
		size_t bytes = 512 + count * (dimension * sizeof(float) + 128);
		for (size_t r = begin; r < begin + count && bytes <= budget; ++r) {
			auto entry = entries[lists.sel->get_index(r)];
			for (size_t i = entry.offset; i < entry.offset + entry.length && bytes <= budget; ++i)
				bytes += 320 + 4 * strings[children.sel->get_index(i)].GetSize();
		}
		if (bytes <= budget)
			return count;
		if (count == 1)
			throw InvalidInputException(
			    "text_map_to_catalogue: a partition cannot fit anofox_tab_text_catalogue_memory; increase the setting");
		count = (count + 1) / 2;
	}
}
// Block loading is independent of the inference batch shape and the scan's threads.
std::shared_ptr<const catalogue::Block> LoadBlock(DataChunk &chunk, size_t begin, size_t count, size_t dimension,
                                                  size_t budget) {
	auto block = std::make_shared<catalogue::Block>(dimension, count);
	std::vector<text_numbers::TokenSet> sets;
	size_t transient_bytes = 0;
	for (size_t r = begin; r < begin + count; ++r) {
		auto embedding = StringValue::Get(chunk.GetValue(0, r));
		if (embedding.size() != dimension * sizeof(float))
			throw InternalException("invalid catalogue embedding size");
		std::memcpy(block->vectors.get() + (r - begin) * dimension, embedding.data(), embedding.size());
		block->keys.push_back(chunk.GetValue(1, r).GetValue<int32_t>());
		block->rows.push_back(chunk.GetValue(2, r).GetValue<uint64_t>());
		block->orders.push_back(chunk.GetValue(3, r).GetValue<uint64_t>());
		sets.push_back(ReadTokens(chunk.GetValue(4, r)));
		for (auto &token : sets.back())
			transient_bytes += token.size() + 128;
	}
	block->count = count;
	block->Finish(sets);
	if (block->Bytes() + transient_bytes > budget)
		throw InvalidInputException(
		    "text_map_to_catalogue: a partition cannot fit anofox_tab_text_catalogue_memory; increase the setting");
	return block;
}
template <class VISITOR>
void VisitBlocks(const Catalogue &cat, VISITOR visitor) {
	if (!cat.spill) {
		for (auto &block : cat.blocks)
			visitor(*block);
		return;
	}
	ColumnDataScanState scan;
	cat.vectors->InitializeScan(scan);
	DataChunk chunk;
	cat.vectors->InitializeScanChunk(chunk);
	while (cat.vectors->Scan(scan, chunk)) {
		for (size_t begin = 0; begin < chunk.size();) {
			TextInterruptScope::Check();
			auto count = FittingBlockRows(chunk, begin, std::min(cat.block_rows, size_t(chunk.size()) - begin),
			                              cat.dimension, cat.workspace_budget * 7 / 8);
			auto block = LoadBlock(chunk, begin, count, cat.dimension, cat.workspace_budget * 7 / 8);
			begin += count;
			visitor(*block);
		}
	}
}
void Phase(const char *name, std::chrono::steady_clock::time_point start) {
    if (!std::getenv("ANOFOX_TEXT_CATALOGUE_PROFILE")) return;
    auto ns = [](auto point) { return std::chrono::duration_cast<std::chrono::nanoseconds>(point.time_since_epoch()).count(); };
    AnofoxTrace(AnofoxLogLevel::Info, std::string("catalogue_phase ") + name + " " +
                std::to_string(ns(start)) + " " + std::to_string(ns(std::chrono::steady_clock::now())));
}
std::vector<text_embed::Vector> EmbedTexts(const Catalogue &cat, ClientContext &context,
    const std::vector<std::string> &texts, text_embed::Kind kind,
    std::map<std::string, text_embed::Vector> &cache, size_t &cache_bytes, size_t cache_budget, size_t &calls) {
    std::vector<text_embed::Vector> result(texts.size());
    std::map<std::string, size_t> missing;
    std::vector<std::string> unique;
    for (size_t i = 0; i < texts.size(); ++i) {
        auto found = cache.find(texts[i]);
        if (found != cache.end()) result[i] = found->second;
        else if (missing.emplace(texts[i], unique.size()).second) unique.push_back(texts[i]);
    }
    auto vectors = catalogue::ParallelMap(unique.size(), cat.workers, [&](size_t i) {
        TextInterruptScope scope(&context);
        // Keep a fixed one-row shape even when the shared runtime has other callers.
        return *cat.embedder->Embed({unique[i]}, kind, true, true, false)[0];
    }, cat.work_pool.get());
    calls += unique.size();
    for (size_t i = 0; i < texts.size(); ++i) if (result[i].empty()) result[i] = vectors[missing.at(texts[i])];
    for (size_t i = 0; i < unique.size(); ++i) {
        auto bytes = unique[i].size() + vectors[i].size() * sizeof(float) + 128;
        if (cache_bytes + bytes <= cache_budget) { cache.emplace(unique[i], std::move(vectors[i])); cache_bytes += bytes; }
    }
    return result;
}
std::shared_ptr<const Catalogue> BuildCatalogue(ClientContext &context, const CatalogueBind &bind, Value handle) {
	auto cat = std::make_shared<Catalogue>();
	Value setting;
	duckdb_compat::TryGetContextSetting(context, "anofox_tab_text_catalogue_memory", setting);
	cat->budget = CatalogueBudget(context, setting.GetValue<string>());
	cat->dimension = text_embed::GetModelSpec(bind.model).dimension;
	Value threads;
	duckdb_compat::TryGetContextSetting(context, "threads", threads);
	cat->workers = std::min<int64_t>(8, std::max<int64_t>(1, threads.GetValue<int64_t>()));
	cat->workspace_budget = cat->budget / (2 * cat->workers);
	cat->block_rows = std::min<size_t>(256, cat->workspace_budget / (4 * (cat->dimension * sizeof(float) + 256)));
	if (handle.IsNull())
		return cat;
	auto registry = Registry(context);
	{
		std::lock_guard<std::mutex> guard(registry->mutex);
		cat->source = registry->stores.at(handle.GetValue<uint64_t>());
	}
	if (!cat->source->rows.Count())
		return cat;
	if (!cat->block_rows)
		throw InvalidInputException(
		    "text_map_to_catalogue: a partition cannot fit anofox_tab_text_catalogue_memory; increase the setting");
	auto load_start = std::chrono::steady_clock::now();
	cat->embedder = text_embed::LoadEmbedder(context, bind.model);
	cat->work_pool = std::make_shared<catalogue::WorkPool>(cat->workers);
	Phase("model_load", load_start);
	vector<LogicalType> types = {LogicalTypeId::BLOB, LogicalTypeId::INTEGER, LogicalTypeId::UBIGINT,
	                             LogicalTypeId::UBIGINT, LogicalType::LIST(LogicalTypeId::VARCHAR)};
	cat->vectors = std::make_shared<ColumnDataCollection>(context, types);
	DataChunk output;
	output.Initialize(context, types, cat->block_rows);
	size_t written = 0, resident = 0;
	double embedding_seconds = 0;
	size_t embedding_calls = 0;
	auto retain = [&](DataChunk &chunk) {
		for (size_t begin = 0; begin < chunk.size() && !cat->spill;) {
			auto count =
			    FittingBlockRows(chunk, begin, chunk.size() - begin, cat->dimension, cat->workspace_budget * 7 / 8);
			auto block = LoadBlock(chunk, begin, count, cat->dimension, cat->workspace_budget * 7 / 8);
			begin += count;
			if (resident + block->Bytes() <= cat->budget / 2) {
				resident += block->Bytes();
				cat->blocks.push_back(block);
			} else {
				cat->spill = true;
				cat->blocks.clear();
			}
		}
	};
	// Bounded build-only memoization. Singleton inference guarantees identical
	// vectors regardless of partition boundaries and source chunk composition.
	std::map<std::string, text_embed::Vector> cache;
	size_t cache_bytes = 0;
	for (auto &chunk : cat->source->rows.Chunks()) {
		cat->source_offsets.push_back(written);
        for (idx_t begin = 0; begin < chunk.size(); begin += cat->block_rows) {
            auto end = std::min<idx_t>(chunk.size(), begin + cat->block_rows);
            std::vector<std::string> texts;
            for (idx_t row = begin; row < end; ++row) texts.push_back(chunk.GetValue(1, row).GetValue<string>());
            auto started = std::chrono::steady_clock::now();
            auto embeddings = EmbedTexts(*cat, context, texts, text_embed::Kind::Passage, cache, cache_bytes,
                                        cat->budget / 16, embedding_calls);
            embedding_seconds += Elapsed(started);
            Phase("catalogue_embedding", started);
            for (idx_t row = begin; row < end; ++row) {
            TextInterruptScope::Check();
            const auto &text = texts[row - begin];
            const auto &embedding = embeddings[row - begin];
			auto tokens = bind.numbers ? text_numbers::Tokens(text) : text_numbers::TokenSet {};
			auto r = output.size();
			output.SetCardinality(r + 1);
			output.SetValue(0, r, EmbeddingValue(embedding));
			output.SetValue(1, r, chunk.GetValue(2, row));
			output.SetValue(2, r, Value::UBIGINT(written++));
			output.SetValue(3, r, chunk.GetValue(3, row));
			output.SetValue(4, r, TokenValue(tokens));
			if (output.size() == cat->block_rows) {
				cat->vectors->Append(output);
				retain(output);
				output.Reset();
			}
		}
	}
	}
	if (output.size()) {
		cat->vectors->Append(output);
		retain(output);
	}
	if (!cat->spill)
		cat->vectors.reset();
	AnofoxTrace(AnofoxLogLevel::Info, "text_map_to_catalogue: " + std::to_string(written) +
	                                      " descriptions; budget=" + std::to_string(cat->budget) +
	                                      "; path=" + (cat->spill ? "spill" : "resident") +
	                                      "; catalogue_embedding_seconds=" + std::to_string(embedding_seconds) + "; catalogue_embedding_calls=" + std::to_string(embedding_calls));
	return cat;
}
void WriteHit(const Catalogue &cat, const catalogue::Hit &hit, DataChunk &output, idx_t row, idx_t offset,
              bool accept) {
	if (hit.key < 0)
		return;
	auto it = std::upper_bound(cat.source_offsets.begin(), cat.source_offsets.end(), hit.row);
	auto chunk_index = size_t(it - cat.source_offsets.begin() - 1);
	DataChunk source;
	cat.source->rows.InitializeScanChunk(source);
	cat.source->rows.FetchChunk(chunk_index, source);
	auto index = hit.row - cat.source_offsets[chunk_index];
	if (accept)
		output.SetValue(offset, row, source.GetValue(0, index));
	output.SetValue(offset + 1, row, source.GetValue(1, index));
	output.SetValue(offset + 2, row, Value::DOUBLE(hit.score));
}
void WriteResult(const Catalogue &cat, const CatalogueBind &bind, const catalogue::TopTwo &top, DataChunk &output,
                 idx_t row) {
	if (top.hits[0].key < 0)
		return;
	WriteHit(cat, top.hits[0], output, row, bind.input_columns,
	         bind.min_score.IsNull() || top.hits[0].score >= bind.min_score.GetValue<double>());
	output.SetValue(bind.input_columns + 3, row, Value(bind.numbers ? "embedding+numbers" : "embedding"));
	WriteHit(cat, top.hits[1], output, row, bind.input_columns + 4, true);
}
void ReferenceRequests(DataChunk &input, DataChunk &output, idx_t columns) {
	output.SetCardinality(input.size());
	for (idx_t c = 0; c < columns; ++c)
		output.data[c].Reference(input.data[c]);
	for (idx_t r = 0; r < input.size(); ++r)
		for (idx_t c = columns; c < output.ColumnCount(); ++c)
			output.SetValue(c, r, Value(output.data[c].GetType()));
}
