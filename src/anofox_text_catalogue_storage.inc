// Included inside the catalogue implementation's private namespace.
double Elapsed(std::chrono::steady_clock::time_point start) {
	return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}
struct CatalogueStore {
	explicit CatalogueStore(ClientContext &context, vector<LogicalType> types) : rows(context, std::move(types)) {
	}
	ColumnDataCollection rows;
	InterruptibleMutex mutex;
};
// Updated concurrently by the holders of the workspace slots. Block peaks are per slot.
struct CatalogueMetrics {
	catalogue::WorkspaceUsage workspace;
	std::atomic<size_t> budget_bytes {0}, block_count {0}, request_batches {0}, block_loads {0}, request_decodes {0};
	std::atomic<size_t> peak_block_bytes {0}, peak_reserved_bytes {0}, peak_staging_bytes {0};
	std::atomic<size_t> source_fetches {0}, source_chunk_inits {0}, temp_bytes_peak {0};
	std::atomic<bool> spill {false};
};
void AtomicUpdateMax(std::atomic<size_t> &target, size_t val) {
	auto current = target.load();
	while (current < val && !target.compare_exchange_weak(current, val)) {
	}
}
struct CatalogueRegistry : ClientContextState {
	std::shared_ptr<CatalogueMetrics> metrics;
	bool metrics_pending = false;
	std::mutex mutex;
	uint64_t next = 1;
	std::map<uint64_t, std::shared_ptr<CatalogueStore>> stores;
	void QueryEnd() override {
		std::lock_guard<std::mutex> guard(mutex);
		if (metrics_pending && metrics) {
			const auto &m = *metrics;
			AnofoxTrace(AnofoxLogLevel::Info,
			            "catalogue_metrics path=" + std::string(m.spill ? "spill" : "resident") + " budget_bytes=" +
			                std::to_string(m.budget_bytes) + " block_count=" + std::to_string(m.block_count) +
			                " request_batches=" + std::to_string(m.request_batches) + " block_loads=" +
			                std::to_string(m.block_loads) + " request_decodes=" + std::to_string(m.request_decodes) +
			                " peak_block_bytes=" + std::to_string(m.peak_block_bytes) +
			                " peak_reserved_bytes=" + std::to_string(m.peak_reserved_bytes) +
			                " peak_staging_bytes=" + std::to_string(m.peak_staging_bytes) +
			                " source_fetches=" + std::to_string(m.source_fetches) +
			                " source_chunk_inits=" + std::to_string(m.source_chunk_inits) +
			                " temp_bytes_peak=" + std::to_string(m.temp_bytes_peak) +
			                " active_holders=" + std::to_string(m.workspace.active_holders.load()) +
			                " peak_holders=" + std::to_string(m.workspace.peak_holders.load()));
		}
		metrics_pending = false;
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
auto TestEmbedder(ClientContext &context, const std::string &model) {
	return model == CatalogueTestEmbedder::MODEL
	           ? context.registered_state->Get<CatalogueTestEmbedder>(CatalogueTestEmbedder::STATE)
			   : nullptr;
}
struct Catalogue {
	size_t budget = 0, dimension = 0, block_rows = 0, workspace_budget = 0, block_budget = 0, workers = 1;
	size_t resident_bytes = 0;
	bool spill = false;
	// Every slot reserves workspace_budget, plus block_budget while blocks are spilled.
	// Callers wait while all slots are taken; their owners share the work pool.
	size_t workspace_slots = 1;
	mutable std::unique_ptr<InterruptibleSemaphore> workspace_semaphore = std::make_unique<InterruptibleSemaphore>(1);
	mutable std::mutex query_cache_mutex; // guards the two members below
	mutable std::map<std::string, text_embed::Vector> query_cache;
	mutable size_t query_cache_bytes = 0;
	std::shared_ptr<CatalogueMetrics> metrics;
	std::shared_ptr<catalogue::WorkPool> work_pool;
	std::shared_ptr<CatalogueStore> source;
	std::vector<uint64_t> source_offsets;
	std::shared_ptr<text_embed::Embedder> embedder;
	shared_ptr<CatalogueTestEmbedder> test_embedder;
	std::shared_ptr<ColumnDataCollection> vectors;
	std::vector<std::shared_ptr<const catalogue::Block>> blocks;
};
// One workspace slot. The holder count changes strictly inside permit ownership,
// including exceptional exits.
class WorkspaceSlotGuard {
	InterruptibleSemaphore::Permit permit;
	catalogue::WorkspaceUsage &usage;

public:
	explicit WorkspaceSlotGuard(const Catalogue &cat)
	    : permit(cat.workspace_semaphore->Acquire()), usage(cat.metrics->workspace) {
		AtomicUpdateMax(usage.peak_holders, usage.active_holders.fetch_add(1) + 1);
	}
	~WorkspaceSlotGuard() {
		--usage.active_holders;
	}
	WorkspaceSlotGuard(const WorkspaceSlotGuard &) = delete;
	WorkspaceSlotGuard &operator=(const WorkspaceSlotGuard &) = delete;
};
struct CatalogueState : GlobalTableFunctionState {
	InterruptibleMutex mutex;
	std::shared_ptr<const Catalogue> catalogue;
	idx_t MaxThreads() const override {
		return MAX_THREADS;
	}
};
struct CatalogueLocal : LocalTableFunctionState {
	std::unique_ptr<ColumnDataCollection> requests;
	ColumnDataScanState output_scan;
	DataChunk request_chunk, source_chunk;
	size_t request_row = 0, source_index = NumericLimits<size_t>::Maximum();
	bool scan_started = false, draining = false;
	double embedding_seconds = 0, scoring_seconds = 0, output_seconds = 0;
	size_t embedding_calls = 0;
	bool reported = false;
};
void BudgetError() {
	throw InvalidInputException("text_map_to_catalogue: a partition or request cannot fit "
	                            "anofox_tab_text_catalogue_memory; increase the setting");
}
void ObserveMemory(const Catalogue &cat, size_t loaded = 0) {
	// Workspace and block-construction allowances are disjoint and independent of W.
	// Every slot has its own workspace. Resident blocks are constructed once, before the
	// catalogue is shared; spilled blocks are loaded by each slot. Buffer-managed
	// input/output storage is separate.
	const auto reserved = cat.resident_bytes + cat.workspace_slots * cat.workspace_budget +
	                      (cat.spill ? cat.workspace_slots * cat.block_budget : cat.block_budget);
	if (reserved > cat.budget)
		BudgetError();
	AtomicUpdateMax(cat.metrics->peak_reserved_bytes, reserved);
	AtomicUpdateMax(cat.metrics->peak_block_bytes, cat.resident_bytes + loaded);
}
void ObserveSpill(ClientContext &context, const Catalogue &cat) {
	size_t bytes = 0;
	for (auto &file : BufferManager::GetBufferManager(context).GetTemporaryFiles())
		bytes += file.size;
	AtomicUpdateMax(cat.metrics->temp_bytes_peak, bytes);
}
// Borrow the vector string before any owning copy; preserve the embedder's UTF-8
// boundary rule. Numerical normalization uses this same bounded input prefix.
std::string_view BoundedText(DataChunk &chunk, idx_t column, idx_t row) {
	UnifiedVectorFormat format;
	chunk.data[column].ToUnifiedFormat(chunk.size(), format);
	const auto index = format.sel->get_index(row);
	if (!format.validity.RowIsValid(index))
		return {};
	auto value = UnifiedVectorFormat::GetData<string_t>(format)[index];
	auto bytes = std::min<size_t>(value.GetSize(), text_embed::MAX_INPUT_BYTES);
	const auto ptr = value.GetDataUnsafe();
	if (bytes < value.GetSize())
		while (bytes && (static_cast<unsigned char>(ptr[bytes]) & 0xC0) == 0x80)
			--bytes;
	return {ptr, bytes};
}
bool NullText(DataChunk &chunk, idx_t column, idx_t row) {
	UnifiedVectorFormat format;
	chunk.data[column].ToUnifiedFormat(chunk.size(), format);
	return !format.validity.RowIsValid(format.sel->get_index(row));
}
size_t TextWorkspace(std::string_view text, size_t dimension, size_t workers, bool numbers) {
	const auto base = 1024 + 3 * dimension * sizeof(float) + workers * sizeof(catalogue::TopTwo) + 4 * text.size();
	if (!numbers)
		return base;
	// Bound numeric set/range nodes before normalization, including repeated mentions.
	// Each supported match contains a digit run; tuple/standard matches use fewer nodes.
	size_t runs = 0, longest = 0, current = 0;
	for (auto c : text) {
		if (c >= '0' && c <= '9') {
			if (!current)
				++runs;
			longest = std::max(longest, ++current);
		} else
			current = 0;
	}
	return base + 1024 * runs + 8 * longest;
}
size_t BlockRows(size_t block_budget, size_t dimension) {
	return std::min<size_t>(STANDARD_VECTOR_SIZE, block_budget / (dimension * sizeof(float) + 256));
}
// The part of a slot's workspace that no request row can use: its share of the query
// cache and the overlap tiles of the workers.
size_t WorkspaceOverhead(const Catalogue &cat, size_t slots, size_t block_rows) {
	const auto scratch =
	    catalogue::Block::QUERY_TILE_ROWS * (block_rows * sizeof(uint32_t) + sizeof(std::vector<uint32_t>));
	return cat.budget / 32 / slots + (8192 + scratch) * cat.workers;
}
size_t TileAllowance(const Catalogue &cat) {
	const auto overhead = WorkspaceOverhead(cat, cat.workspace_slots, cat.block_rows);
	if (cat.workspace_budget <= overhead)
		BudgetError();
	return cat.workspace_budget - overhead;
}
// More threads than one slot's workers can use are split into up to four slots, as
// long as every slot still fits a block and a text of the maximum length.
size_t ChooseWorkspaceSlots(const Catalogue &cat, size_t threads) {
	const auto longest_text = 1024 + 3 * cat.dimension * sizeof(float) + cat.workers * sizeof(catalogue::TopTwo) +
	                          4 * text_embed::MAX_INPUT_BYTES;
	const auto smallest_block = 16384 + 2 * (cat.dimension * sizeof(float) + 256);
	for (size_t slots = std::min<size_t>(4, threads / cat.workers); slots > 1; --slots) {
		// Resident blocks have the larger scratch tiles, so they decide the overhead.
		const auto overhead = WorkspaceOverhead(cat, slots, BlockRows(cat.budget / 4, cat.dimension));
		if (cat.budget / 2 / slots > overhead + std::max<size_t>(65536, longest_text) &&
		    cat.budget / 4 / slots >= smallest_block)
			return slots;
	}
	return 1;
}
size_t TextTileEnd(const Catalogue &cat, DataChunk &input, idx_t column, size_t begin, bool numbers) {
	size_t used = 0, end = begin;
	const auto allowance = TileAllowance(cat);
	for (; end < input.size(); ++end) {
		const auto bytes = TextWorkspace(BoundedText(input, column, end), cat.dimension, cat.workers, numbers);
		if (bytes > allowance - used)
			break;
		used += bytes;
	}
	if (end == begin)
		BudgetError();
	AtomicUpdateMax(cat.metrics->peak_staging_bytes, used);
	return end;
}
void ReportTiming(CatalogueLocal &state) {
	if (state.reported)
		return;
	state.reported = true;
	AnofoxTrace(AnofoxLogLevel::Info,
	            "text_map_to_catalogue: query_embedding_seconds=" + std::to_string(state.embedding_seconds) +
	                "; scoring_worker_seconds=" + std::to_string(state.scoring_seconds) +
	                "; output_worker_seconds=" + std::to_string(state.output_seconds) +
	                "; query_embedding_calls=" + std::to_string(state.embedding_calls));
}
unique_ptr<LocalTableFunctionState> InitLocal(ExecutionContext &, TableFunctionInitInput &,
                                              GlobalTableFunctionState *) {
	return make_uniq<CatalogueLocal>();
}
Value EmbeddingValue(const text_embed::Vector &embedding) {
	return Value::BLOB(reinterpret_cast<const_data_ptr_t>(embedding.data()), embedding.size() * sizeof(float));
}
// A LIST(VARCHAR) token column, borrowed from its chunk without materializing Values.
struct TokenLists {
	UnifiedVectorFormat lists, children;
	const list_entry_t *entries;
	const string_t *strings;
	TokenLists(DataChunk &chunk, idx_t column) {
		duckdb_compat::ToUnifiedFormat(chunk.data[column], chunk.size(), lists);
		auto &child = ListVector::GetEntry(chunk.data[column]);
		duckdb_compat::ToUnifiedFormat(child, ListVector::GetListSize(chunk.data[column]), children);
		entries = UnifiedVectorFormat::GetData<list_entry_t>(lists);
		strings = UnifiedVectorFormat::GetData<string_t>(children);
	}
	//! Calls visit(const string_t &) per token until it returns false. A NULL list has no tokens.
	template <class VISITOR>
	void Visit(size_t row, VISITOR visit) const {
		const auto index = lists.sel->get_index(row);
		if (!lists.validity.RowIsValid(index))
			return;
		const auto &entry = entries[index];
		for (idx_t i = entry.offset; i < entry.offset + entry.length; ++i)
			if (!visit(strings[children.sel->get_index(i)]))
				return;
	}
	text_numbers::TokenSet Read(size_t row) const {
		text_numbers::TokenSet tokens;
		Visit(row, [&](const string_t &token) {
			tokens.insert(token.GetString());
			return true;
		});
		return tokens;
	}
};
Value TokenValue(const text_numbers::TokenSet &tokens) {
	vector<Value> values;
	for (auto &token : tokens)
		values.emplace_back(token);
	return Value::LIST(LogicalTypeId::VARCHAR, std::move(values));
}
// Inspect buffer-managed token strings without copying them into heap sets.
// This conservative bound includes transient sets, CSR construction and vector slack.
size_t BlockBytes(size_t dimension, size_t count) {
	return 8192 + 2 * dimension * sizeof(float) + count * (dimension * sizeof(float) + 128);
}
size_t BlockTokenBytes(size_t length) {
	return 320 + 4 * length;
}
//! Returns 0 if even a single row exceeds the budget.
size_t TryFittingBlockRows(DataChunk &chunk, size_t begin, size_t count, size_t dimension, size_t budget) {
	const TokenLists tokens(chunk, 4);
	for (;;) {
		size_t bytes = BlockBytes(dimension, count);
		for (size_t r = begin; r < begin + count && bytes <= budget; ++r)
			tokens.Visit(r, [&](const string_t &token) {
				bytes += BlockTokenBytes(token.GetSize());
				return bytes <= budget;
			});
		if (bytes <= budget)
			return count;
		if (count == 1)
			return 0;
		count = (count + 1) / 2;
	}
}
void PartitionError() {
	throw InvalidInputException(
	    "text_map_to_catalogue: a partition cannot fit anofox_tab_text_catalogue_memory; increase the setting");
}
size_t FittingBlockRows(DataChunk &chunk, size_t begin, size_t count, size_t dimension, size_t budget) {
	const auto fitting = TryFittingBlockRows(chunk, begin, count, dimension, budget);
	if (!fitting)
		PartitionError();
	return fitting;
}
// Block loading is independent of the inference batch shape and the scan's threads.
std::shared_ptr<const catalogue::Block> LoadBlock(DataChunk &chunk, size_t begin, size_t count, size_t dimension,
                                                  size_t budget) {
	auto block = std::make_shared<catalogue::Block>(dimension, count);
	UnifiedVectorFormat embeddings, keys, rows, orders;
	duckdb_compat::ToUnifiedFormat(chunk.data[0], chunk.size(), embeddings);
	duckdb_compat::ToUnifiedFormat(chunk.data[1], chunk.size(), keys);
	duckdb_compat::ToUnifiedFormat(chunk.data[2], chunk.size(), rows);
	duckdb_compat::ToUnifiedFormat(chunk.data[3], chunk.size(), orders);
	const auto embedding_data = UnifiedVectorFormat::GetData<string_t>(embeddings);
	const auto key_data = UnifiedVectorFormat::GetData<int32_t>(keys);
	const auto row_data = UnifiedVectorFormat::GetData<uint64_t>(rows);
	const auto order_data = UnifiedVectorFormat::GetData<uint64_t>(orders);
	const TokenLists tokens(chunk, 4);
	std::vector<text_numbers::TokenSet> sets;
	sets.reserve(count);
	size_t transient_bytes = 0;
	for (size_t r = begin; r < begin + count; ++r) {
		const auto &embedding = embedding_data[embeddings.sel->get_index(r)];
		if (embedding.GetSize() != dimension * sizeof(float))
			throw InternalException("invalid catalogue embedding size");
		std::memcpy(block->vectors.get() + (r - begin) * dimension, embedding.GetData(), embedding.GetSize());
		block->keys.push_back(key_data[keys.sel->get_index(r)]);
		block->rows.push_back(row_data[rows.sel->get_index(r)]);
		block->orders.push_back(order_data[orders.sel->get_index(r)]);
		sets.push_back(tokens.Read(r));
		for (auto &token : sets.back())
			transient_bytes += token.size() + 128;
	}
	block->count = count;
	block->Finish(sets);
	if (block->Bytes() + transient_bytes > budget)
		PartitionError();
	return block;
}
// Decodes the spilled blocks in order. Used by one thread at a time.
class SpilledBlockReader {
	const Catalogue &cat;
	ColumnDataScanState scan;
	DataChunk chunk;
	size_t begin = 0;

public:
	explicit SpilledBlockReader(const Catalogue &cat) : cat(cat) {
		cat.vectors->InitializeScan(scan);
		cat.vectors->InitializeScanChunk(chunk);
	}
	//! Returns nullptr after the last block, and also, with oversized set, if the next row
	//! alone exceeds the budget; that row is then still to be read.
	std::shared_ptr<const catalogue::Block> Next(size_t budget, size_t max_rows, bool &oversized) {
		TextInterruptScope::Check();
		oversized = false;
		while (begin == chunk.size()) {
			begin = 0;
			if (!cat.vectors->Scan(scan, chunk))
				return nullptr;
		}
		const auto count = TryFittingBlockRows(chunk, begin, std::min(max_rows, size_t(chunk.size()) - begin),
		                                       cat.dimension, budget);
		if (!count) {
			oversized = true;
			return nullptr;
		}
		auto block = LoadBlock(chunk, begin, count, cat.dimension, budget);
		begin += count;
		return block;
	}
};
// Visits every block on the calling thread. While a spilled block is visited, the next
// one is decoded in the background: both share the block budget. The block boundaries
// depend on the budget alone, never on timing.
template <class VISITOR>
void VisitBlocks(ClientContext &context, const Catalogue &cat, VISITOR visitor) {
	if (!cat.spill) {
		for (auto &block : cat.blocks)
			visitor(*block);
		return;
	}
	const bool can_prefetch =
	    cat.block_budget >= 2 * (16384 + 4 * cat.dimension * sizeof(float)) && cat.block_rows >= 2;
	const auto load_budget = can_prefetch ? cat.block_budget / 2 : cat.block_budget;
	const auto load_rows = std::min(cat.block_rows, std::max<size_t>(1, BlockRows(load_budget, cat.dimension)));
	SpilledBlockReader reader(cat);
	std::shared_ptr<const catalogue::Block> current, next;
	bool oversized = false;
	// Declared last: on every exit its destructor first finishes a running prefetch,
	// which uses the variables above.
	catalogue::WorkPool prefetch_pool(can_prefetch ? 1 : 0);
	current = reader.Next(load_budget, load_rows, oversized);
	for (;;) {
		bool shares_budget = can_prefetch;
		if (oversized) {
			// This row needs the whole budget, so nothing is decoded beside it.
			current = reader.Next(cat.block_budget, 1, oversized);
			if (oversized)
				PartitionError();
			shares_budget = false;
		}
		if (!current)
			return;
		++cat.metrics->block_loads;
		const auto current_bytes = current->Bytes();
		ObserveMemory(cat, current_bytes);
		if (shares_budget) {
			auto prefetch = prefetch_pool.Submit([&] {
				TextInterruptScope scope(&context);
				next = reader.Next(load_budget, load_rows, oversized);
			});
			visitor(*current);
			prefetch.get();
			if (next)
				ObserveMemory(cat, current_bytes + next->Bytes());
		} else {
			visitor(*current);
			current.reset();
			next = reader.Next(load_budget, load_rows, oversized);
		}
		current = std::move(next);
	}
}
void Phase(const char *name, std::chrono::steady_clock::time_point start) {
	if (!std::getenv("ANOFOX_TEXT_CATALOGUE_PROFILE"))
		return;
	auto ns = [](auto point) {
		return std::chrono::duration_cast<std::chrono::nanoseconds>(point.time_since_epoch()).count();
	};
	AnofoxTrace(AnofoxLogLevel::Info, std::string("catalogue_phase ") + name + " " + std::to_string(ns(start)) + " " +
	                                      std::to_string(ns(std::chrono::steady_clock::now())));
}
// cache_mutex guards cache and cache_bytes. It is never held while embedding.
std::vector<text_embed::Vector> EmbedTexts(const Catalogue &cat, ClientContext &context,
                                           const std::vector<std::string> &texts, text_embed::Kind kind,
                                           std::mutex &cache_mutex, std::map<std::string, text_embed::Vector> &cache,
                                           size_t &cache_bytes, size_t cache_budget, size_t &calls) {
	std::vector<text_embed::Vector> result(texts.size());
	std::map<std::string_view, size_t> missing;
	std::vector<size_t> unique;
	{
		std::lock_guard<std::mutex> guard(cache_mutex);
		for (size_t i = 0; i < texts.size(); ++i) {
			auto found = cache.find(texts[i]);
			if (found != cache.end())
				result[i] = found->second;
			else if (missing.emplace(texts[i], unique.size()).second)
				unique.push_back(i);
		}
	}
	auto vectors = catalogue::ParallelMap(
	    unique.size(), cat.workers,
	    [&](size_t i) {
		    TextInterruptScope scope(&context);
		    // Keep a fixed one-row shape even when the shared runtime has other callers.
		    if (cat.test_embedder)
			    return cat.test_embedder->embed(texts[unique[i]]);
		    return *cat.embedder->Embed({texts[unique[i]]}, kind, true, true, false)[0];
	    },
	    cat.work_pool.get());
	// Sparse vocabulary gathers otherwise retain fault-around pages across the
	// entire execution. All owned forwards are drained; mappings remain valid
	// even for another reader sharing this model. Unsupported platforms do nothing.
	if (!unique.empty() && cat.embedder)
		cat.embedder->Runtime().ReleaseMappedPages();
	calls += unique.size();
	for (size_t i = 0; i < texts.size(); ++i)
		if (result[i].empty())
			result[i] = vectors[missing.at(texts[i])];
	std::lock_guard<std::mutex> guard(cache_mutex);
	for (size_t i = 0; i < unique.size(); ++i) {
		auto bytes = texts[unique[i]].size() + vectors[i].size() * sizeof(float) + 128;
		// Another slot may have added the same text meanwhile.
		if (cache_bytes + bytes <= cache_budget && cache.emplace(texts[unique[i]], std::move(vectors[i])).second)
			cache_bytes += bytes;
	}
	return result;
}
// Spilled blocks are loaded by every slot, so the slots share the block quarter. Falls
// back to a single slot if the largest catalogue row would not fit a slot's share.
void SplitSpillBudget(Catalogue &cat, size_t largest_row_bytes) {
	if (!cat.spill || cat.workspace_slots == 1)
		return;
	const auto slot_budget = cat.block_budget / cat.workspace_slots;
	const auto smallest_block = 16384 + 2 * (cat.dimension * sizeof(float) + 256);
	if (slot_budget >= std::max(smallest_block, largest_row_bytes)) {
		cat.block_budget = slot_budget;
		cat.block_rows = BlockRows(slot_budget, cat.dimension);
	} else {
		cat.workspace_slots = 1;
		cat.workspace_budget = cat.budget / 2;
		cat.workspace_semaphore = std::make_unique<InterruptibleSemaphore>(1);
	}
}
std::shared_ptr<const Catalogue> BuildCatalogue(ClientContext &context, const CatalogueBind &bind, Value handle) {
	auto cat = std::make_shared<Catalogue>();
	Value setting, threads;
	duckdb_compat::TryGetContextSetting(context, "anofox_tab_text_catalogue_memory", setting);
	cat->budget = CatalogueBudget(context, setting.GetValue<string>());
	cat->test_embedder = TestEmbedder(context, bind.model);
	cat->dimension =
	    cat->test_embedder ? CatalogueTestEmbedder::DIMENSION : text_embed::GetModelSpec(bind.model).dimension;
	duckdb_compat::TryGetContextSetting(context, "threads", threads);
	const auto duckdb_threads = static_cast<size_t>((std::max)(int64_t(1), threads.GetValue<int64_t>()));
	cat->workers = std::min<size_t>(static_cast<size_t>(TextMaxWorkers(&context)), duckdb_threads);
	cat->workspace_slots = ChooseWorkspaceSlots(*cat, duckdb_threads);
	cat->workspace_semaphore = std::make_unique<InterruptibleSemaphore>(cat->workspace_slots);
	cat->workspace_budget = cat->budget / 2 / cat->workspace_slots;
	cat->block_budget = cat->budget / 4;
	cat->block_rows = BlockRows(cat->block_budget, cat->dimension);
	cat->metrics = std::make_shared<CatalogueMetrics>();
	cat->metrics->budget_bytes = cat->budget;
	auto registry = Registry(context);
	{
		std::lock_guard<std::mutex> guard(registry->mutex);
		registry->metrics = cat->metrics;
		if (!handle.IsNull()) {
			const auto id = handle.GetValue<uint64_t>();
			auto found = registry->stores.find(id);
			if (found == registry->stores.end())
				throw InternalException("text_map_to_catalogue: missing catalogue handle %llu", id);
			cat->source = found->second;
		}
	}
	if (!cat->source || !cat->source->rows.Count())
		return cat;
	if (!cat->block_rows)
		BudgetError();
	if (cat->source->rows.ChunkCount() > cat->budget / (4 * sizeof(uint64_t)))
		BudgetError();
	cat->source_offsets.reserve(cat->source->rows.ChunkCount());
	cat->resident_bytes = cat->source_offsets.capacity() * sizeof(uint64_t);
	ObserveMemory(*cat);
	auto load_start = std::chrono::steady_clock::now();
	if (!cat->test_embedder)
		cat->embedder = text_embed::LoadEmbedder(context, bind.model);
	cat->work_pool =
	    std::make_shared<catalogue::WorkPool>(std::min(duckdb_threads, cat->workers * cat->workspace_slots));
	Phase("model_load", load_start);
	vector<LogicalType> types = {LogicalTypeId::BLOB, LogicalTypeId::INTEGER, LogicalTypeId::UBIGINT,
	                             LogicalTypeId::UBIGINT, LogicalType::LIST(LogicalTypeId::VARCHAR)};
	cat->vectors = std::make_shared<ColumnDataCollection>(context, types);
	size_t written = 0, embedding_calls = 0;
	double embedding_seconds = 0;
	std::map<std::string, text_embed::Vector> cache;
	std::mutex cache_mutex; // required by EmbedTexts; nothing else uses this cache
	size_t cache_bytes = 0, largest_row_bytes = 0;
	for (auto &chunk : cat->source->rows.Chunks()) {
		cat->source_offsets.push_back(written);
		for (size_t begin = 0; begin < chunk.size();) {
			auto end = TextTileEnd(*cat, chunk, 1, begin, bind.numbers);
			std::vector<std::string> texts;
			texts.reserve(end - begin);
			for (size_t row = begin; row < end; ++row)
				texts.emplace_back(BoundedText(chunk, 1, row));
			auto started = std::chrono::steady_clock::now();
			auto embeddings = EmbedTexts(*cat, context, texts, text_embed::Kind::Passage, cache_mutex, cache,
			                             cache_bytes, cat->budget / 32, embedding_calls);
			embedding_seconds += Elapsed(started);
			Phase("catalogue_embedding", started);
			DataChunk output;
			output.Initialize(context, types, end - begin);
			output.SetCardinality(end - begin);
			for (size_t row = begin; row < end; ++row) {
				TextInterruptScope::Check();
				const auto r = row - begin;
				auto tokens = bind.numbers ? text_numbers::Tokens(texts[r]) : text_numbers::TokenSet {};
				auto row_bytes = BlockBytes(cat->dimension, 1);
				for (const auto &token : tokens)
					row_bytes += BlockTokenBytes(token.size());
				largest_row_bytes = std::max(largest_row_bytes, row_bytes);
				output.SetValue(0, r, EmbeddingValue(embeddings[r]));
				output.SetValue(1, r, chunk.GetValue(2, row));
				output.SetValue(2, r, Value::UBIGINT(written++));
				output.SetValue(3, r, chunk.GetValue(3, row));
				output.SetValue(4, r, TokenValue(tokens));
			}
			cat->vectors->Append(output);
			// Construction also uses the one reserved block area; retained blocks use
			// at most the other quarter. No per-worker or per-local block allocations.
			for (size_t pos = 0; pos < output.size() && !cat->spill;) {
				auto count = FittingBlockRows(output, pos, std::min<size_t>(cat->block_rows, output.size() - pos),
				                              cat->dimension, cat->block_budget);
				auto block = LoadBlock(output, pos, count, cat->dimension, cat->block_budget);
				pos += count;
				ObserveMemory(*cat, block->Bytes());
				const auto bytes = block->Bytes() + 64;
				if (cat->resident_bytes + bytes <= cat->budget / 4) {
					cat->resident_bytes += bytes;
					cat->blocks.push_back(block);
				} else {
					cat->spill = true;
					cat->blocks.clear();
					cat->resident_bytes = cat->source_offsets.capacity() * sizeof(uint64_t);
				}
			}
			ObserveSpill(context, *cat);
			begin = end;
		}
	}
	if (!cat->spill) {
		cat->vectors.reset();
		cat->metrics->block_count = cat->blocks.size();
	}
	SplitSpillBudget(*cat, largest_row_bytes);
	cat->metrics->spill = cat->spill;
	AnofoxTrace(AnofoxLogLevel::Info, "text_map_to_catalogue: " + std::to_string(written) +
	                                      " descriptions; budget=" + std::to_string(cat->budget) +
	                                      "; path=" + (cat->spill ? "spill" : "resident") +
	                                      "; workers=" + std::to_string(cat->workers) +
	                                      "; workspace_slots=" + std::to_string(cat->workspace_slots) +
	                                      "; catalogue_embedding_seconds=" + std::to_string(embedding_seconds) +
	                                      "; catalogue_embedding_calls=" + std::to_string(embedding_calls));
	return cat;
}
void WriteHit(const Catalogue &cat, CatalogueLocal &local, const catalogue::Hit &hit, DataChunk &output, idx_t row,
              idx_t offset, bool accept) {
	if (hit.key < 0)
		return;
	auto it = std::upper_bound(cat.source_offsets.begin(), cat.source_offsets.end(), hit.row);
	auto chunk_index = size_t(it - cat.source_offsets.begin() - 1);
	if (!local.source_chunk.ColumnCount()) {
		cat.source->rows.InitializeScanChunk(local.source_chunk);
		++cat.metrics->source_chunk_inits;
	}
	if (local.source_index != chunk_index) {
		cat.source->rows.FetchChunk(chunk_index, local.source_chunk);
		local.source_index = chunk_index;
		++cat.metrics->source_fetches;
	}
	auto &source = local.source_chunk;
	auto index = hit.row - cat.source_offsets[chunk_index];
	if (accept)
		output.SetValue(offset, row, source.GetValue(0, index));
	output.SetValue(offset + 1, row, source.GetValue(1, index));
	output.SetValue(offset + 2, row, Value::DOUBLE(hit.score));
}
void WriteResult(const Catalogue &cat, CatalogueLocal &local, const CatalogueBind &bind, const catalogue::TopTwo &top,
                 DataChunk &output, idx_t row) {
	if (top.hits[0].key < 0)
		return;
	WriteHit(cat, local, top.hits[0], output, row, bind.input_columns,
	         bind.min_score.IsNull() || top.hits[0].score >= bind.min_score.GetValue<double>());
	output.SetValue(bind.input_columns + 3, row, Value(bind.numbers ? "embedding+numbers" : "embedding"));
	WriteHit(cat, local, top.hits[1], output, row, bind.input_columns + 4, true);
}
void ReferenceRequests(DataChunk &input, DataChunk &output, idx_t columns) {
	output.SetCardinality(input.size());
	for (idx_t c = 0; c < columns; ++c)
		output.data[c].Reference(input.data[c]);
	for (idx_t r = 0; r < input.size(); ++r)
		for (idx_t c = columns; c < output.ColumnCount(); ++c)
			output.SetValue(c, r, Value(output.data[c].GetType()));
}
