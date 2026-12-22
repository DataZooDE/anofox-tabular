#include "anofox_text_dedupe_execution.hpp"
#include "anofox_text_dedupe_candidates.hpp"
#include "duckdb/main/client_context_state.hpp"
#include "duckdb/execution/execution_context.hpp"
#include "anofox_duckdb_vectors.hpp"
#include <map>

namespace duckdb {
namespace anofox {
namespace dedupe {
namespace {
struct ExecutionRegistry : ClientContextState {
    std::mutex mutex;
    uint64_t next = 1;
    std::map<uint64_t,std::shared_ptr<Preparation>> executions;
    void QueryEnd() override {
        std::lock_guard<std::mutex> guard(mutex);
        executions.clear();
    }
};
auto Registry(ClientContext &context) {
    return context.registered_state->GetOrCreate<ExecutionRegistry>("anofox.text_dedupe.executions");
}
struct PrepareBind : TableFunctionData {
    LogicalType id_type;
    string region;
    bool truncate;
};
struct PrepareState : GlobalTableFunctionState {
    uint64_t handle;
    uint64_t last_block=0;
    bool spill_announced=false;
    idx_t input_row=0;
    std::shared_ptr<Preparation> preparation;
};
struct KnnBind : TableFunctionData {
    size_t k;
    RetrievalBackend backend = RetrievalBackend::Auto;
};
struct KnnState : GlobalTableFunctionState {
    idx_t input_row=0, position=0;
    unique_ptr<BlockCandidates> candidates;
};
unique_ptr<FunctionData> BindKnn(ClientContext &,TableFunctionBindInput &input,
                                vector<LogicalType> &types,duckdb_compat::BindNames &names) {
    if (input.input_table_types.size()!=5)
        throw BinderException("text_dedupe_clusters: invalid retrieval input");
    for (const auto &type : input.input_table_types)
        if (type.id()!=LogicalTypeId::UBIGINT)
            throw BinderException("text_dedupe_clusters: invalid retrieval input");
    if (input.inputs[1].IsNull() || input.inputs[1].GetValue<int64_t>()<1 || input.inputs[1].GetValue<int64_t>()>1000)
        throw BinderException("text_dedupe_clusters: invalid retrieval neighbour limit");
    auto bind=make_uniq<KnnBind>();
    bind->k=input.inputs[1].GetValue<int64_t>();
    if (auto retrieval = duckdb_compat::FindNamedParameter(input.named_parameters, "retrieval")) {
        if (retrieval->IsNull())
            throw BinderException("text_dedupe_clusters: NULL internal retrieval backend");
        bind->backend = ParseRetrievalBackend(retrieval->GetValue<string>());
        if (!IS_DUCKDB_2_OR_LATER &&
            (bind->backend == RetrievalBackend::DuckIR || bind->backend == RetrievalBackend::Vss)) {
            throw BinderException("text_dedupe_clusters: retrieval '" + retrieval->GetValue<string>() +
                                  "' requires DuckDB 2.0+");
        }
    }
    types={LogicalTypeId::UBIGINT,LogicalTypeId::UBIGINT,LogicalTypeId::UBIGINT};
    for (auto name : {"handle","a","b"}) names.emplace_back(name);
    return std::move(bind);
}
unique_ptr<GlobalTableFunctionState> InitKnn(ClientContext &,TableFunctionInitInput &) {
    return make_uniq<KnnState>();
}
OperatorResultType Knn(ExecutionContext &execution,TableFunctionInput &data,DataChunk &input,DataChunk &output) {
    TextInterruptScope scope(&execution.client);
    auto &state=data.global_state->Cast<KnnState>();
    const auto &bind=data.bind_data->Cast<KnnBind>();
    idx_t emitted=0;
    while (state.input_row<input.size()) {
        TextInterruptScope::Check();
        const auto handle=input.GetValue(0,state.input_row);
        if (!state.candidates) {
            for (idx_t col=0;col<5;++col)
                if (input.GetValue(col,state.input_row).IsNull())
                    throw InvalidInputException("text_dedupe_clusters: NULL internal retrieval input");
            auto preparation=GetPreparedExecution(execution.client,handle.GetValue<uint64_t>());
            const auto started=std::chrono::steady_clock::now();
            preparation->hub_groups+=input.GetValue(3,state.input_row).GetValue<uint64_t>();
            preparation->hub_members+=input.GetValue(4,state.input_row).GetValue<uint64_t>();
            AnofoxTrace(AnofoxLogLevel::Info,"text_dedupe: phase=retrieval");
            preparation->largest_block=std::max(preparation->largest_block,input.GetValue(2,state.input_row).GetValue<uint64_t>());
            state.candidates=make_uniq<BlockCandidates>(execution.client,preparation->rows,
                input.GetValue(1,state.input_row).GetValue<uint64_t>(),
                input.GetValue(2,state.input_row).GetValue<uint64_t>(),bind.k,bind.backend);
            preparation->retrieval_seconds+=std::chrono::duration<double>(std::chrono::steady_clock::now()-started).count();
        }
        while (state.position<state.candidates->Count() && emitted<STANDARD_VECTOR_SIZE) {
            const auto pair=state.candidates->Get(state.position++);
            output.SetValue(0,emitted,handle);
            output.SetValue(1,emitted,Value::UBIGINT(pair.first));
            output.SetValue(2,emitted++,Value::UBIGINT(pair.second));
        }
        if (state.position==state.candidates->Count()) {
            state.candidates.reset(); state.position=0; ++state.input_row;
        }
        if (emitted==STANDARD_VECTOR_SIZE) {
            duckdb_compat::SetChildCardinality(output,emitted);
            return OperatorResultType::HAVE_MORE_OUTPUT;
        }
    }
    state.input_row=0;
    duckdb_compat::SetChildCardinality(output,emitted);
    return OperatorResultType::NEED_MORE_INPUT;
}
struct StrictBind : TableFunctionData { size_t maximum; vector<string> columns; };
struct StrictState : GlobalTableFunctionState {
    idx_t input_row=0,seen=0,i=0,j=1;
    uint64_t group=0,handle=0,size=0;
    bool active=false,ready=false,announced=false;
    vector<uint64_t> members;
    unique_ptr<ScopedWorkspace> workspace;
    std::shared_ptr<Preparation> preparation;
};
unique_ptr<FunctionData> BindStrict(ClientContext &,TableFunctionBindInput &input,
        vector<LogicalType> &types,duckdb_compat::BindNames &names) {
    if (input.input_table_types.size()!=6) throw BinderException("text_dedupe_clusters: invalid strict input");
    for (const auto &type : input.input_table_types)
        if (type.id()!=LogicalTypeId::UBIGINT) throw BinderException("text_dedupe_clusters: invalid strict input");
    if (input.inputs[1].IsNull() || input.inputs[1].GetValue<int64_t>()<2 || input.inputs[1].GetValue<int64_t>()>1000)
        throw BinderException("text_dedupe_clusters: invalid strict group limit");
    auto bind=make_uniq<StrictBind>(); bind->maximum=input.inputs[1].GetValue<int64_t>();
    for (const auto &column : ListValue::GetChildren(input.inputs[2])) bind->columns.push_back(column.GetValue<string>());
    types={LogicalTypeId::UBIGINT,LogicalTypeId::UBIGINT,LogicalTypeId::UBIGINT};
    for (auto name : {"handle","a","b"}) names.emplace_back(name);
    return std::move(bind);
}
unique_ptr<GlobalTableFunctionState> InitStrict(ClientContext &context,TableFunctionInitInput &) {
    auto state=make_uniq<StrictState>();
    state->workspace=make_uniq<ScopedWorkspace>(BufferManager::GetBufferManager(context),16384);
    state->members.reserve(1000);
    return std::move(state);
}
OperatorResultType Strict(ExecutionContext &execution,TableFunctionInput &data,DataChunk &input,DataChunk &output) {
    TextInterruptScope scope(&execution.client);
    auto &state=data.global_state->Cast<StrictState>();
    const auto &bind=data.bind_data->Cast<StrictBind>();
    const auto started=std::chrono::steady_clock::now();
    idx_t emitted=0;
    if (!state.announced) {
        state.announced=true;
        AnofoxTrace(AnofoxLogLevel::Info,"text_dedupe: phase=strict");
    }
    auto finish=[&](OperatorResultType result) {
        if (state.preparation) state.preparation->strict_seconds+=std::chrono::duration<double>(std::chrono::steady_clock::now()-started).count();
        duckdb_compat::SetChildCardinality(output,emitted);
        return result;
    };
    for (;;) {
        TextInterruptScope::Check();
        if (state.ready) {
            while (state.i+1<state.members.size() && emitted<STANDARD_VECTOR_SIZE) {
                if (!(emitted%1024)) TextInterruptScope::Check();
                output.SetValue(0,emitted,Value::UBIGINT(state.handle));
                output.SetValue(1,emitted,Value::UBIGINT(state.members[state.i]));
                output.SetValue(2,emitted++,Value::UBIGINT(state.members[state.j]));
                if (++state.j==state.members.size()) { ++state.i; state.j=state.i+1; }
            }
            if (emitted==STANDARD_VECTOR_SIZE) return finish(OperatorResultType::HAVE_MORE_OUTPUT);
            state.members.clear(); state.ready=false; state.active=false; state.i=0; state.j=1;
        }
        if (state.input_row==input.size()) {
            state.input_row=0;
            return finish(OperatorResultType::NEED_MORE_INPUT);
        }
        const auto row=state.input_row++;
        for (idx_t col=0;col<6;++col)
            if (input.GetValue(col,row).IsNull()) throw InternalException("text_dedupe_clusters: NULL strict group metadata");
        const auto handle=input.GetValue(0,row).GetValue<uint64_t>();
        const auto group=input.GetValue(1,row).GetValue<uint64_t>();
        const auto block=input.GetValue(2,row).GetValue<uint64_t>();
        const auto column=input.GetValue(3,row).GetValue<uint64_t>();
        const auto size=input.GetValue(4,row).GetValue<uint64_t>();
        const auto ordinal=input.GetValue(5,row).GetValue<uint64_t>();
        if (!state.active) {
            state.active=true; state.group=group; state.handle=handle; state.size=size; state.seen=0;
            state.preparation=GetPreparedExecution(execution.client,handle);
            if (!size || column>=bind.columns.size()) throw InternalException("text_dedupe_clusters: invalid strict group metadata");
            if (size>bind.maximum) {
                ++state.preparation->skipped_groups; state.preparation->skipped_members+=size;
                state.preparation->omitted_pairs+=size*(size-1)/2;
                AnofoxTrace(AnofoxLogLevel::Warn,"text_dedupe: skipped strict group column="+bind.columns[column]+
                    " block="+std::to_string(block)+" size="+std::to_string(size)+" limit="+std::to_string(bind.maximum));
            }
        }
        if (group!=state.group || handle!=state.handle || size!=state.size)
            throw InternalException("text_dedupe_clusters: noncontiguous strict group");
        if (size>bind.maximum) {
            auto counters=state.preparation->row_counters.Get(ordinal);
            ++counters.strict_skipped; state.preparation->row_counters.Set(ordinal,counters);
        } else {
            if (!state.members.empty() && ordinal<=state.members.back())
                throw InternalException("text_dedupe_clusters: nonmonotonic strict members");
            state.members.push_back(ordinal);
        }
        if (++state.seen==size) state.ready=true;
    }
}
OperatorFinalizeResultType FinishStrict(ExecutionContext &,TableFunctionInput &data,DataChunk &) {
    const auto &state=data.global_state->Cast<StrictState>();
    if (state.active || state.ready) throw InternalException("text_dedupe_clusters: incomplete strict group");
    return OperatorFinalizeResultType::FINISHED;
}
LogicalType StrictKeyType() {
    return LogicalType::STRUCT({{"column_ordinal",LogicalTypeId::BIGINT},{"value",LogicalTypeId::BLOB}});
}
unique_ptr<FunctionData> BindPrepare(ClientContext &,TableFunctionBindInput &input,
                                    vector<LogicalType> &types,duckdb_compat::BindNames &names) {
    if (input.input_table_types.size()!=5 || input.input_table_types[1].id()!=LogicalTypeId::UBIGINT ||
        input.input_table_types[2].id()!=LogicalTypeId::UBIGINT ||
        input.input_table_types[3]!=LogicalType::LIST(LogicalTypeId::VARCHAR) ||
        input.input_table_types[4]!=LogicalType::LIST(LogicalTypeId::VARCHAR))
        throw BinderException("text_dedupe_clusters: invalid preparation input");
    if (input.inputs[1].IsNull() || input.inputs[2].IsNull())
        throw BinderException("text_dedupe_clusters: NULL internal preparation option");
    auto bind=make_uniq<PrepareBind>();
    bind->id_type=input.input_table_types[0];
    bind->region=input.inputs[1].GetValue<string>();
    bind->truncate=input.inputs[2].GetValue<bool>();
    types={bind->id_type,LogicalTypeId::UBIGINT,LogicalTypeId::UBIGINT,LogicalTypeId::UBIGINT,
           LogicalType::LIST(StrictKeyType()),LogicalTypeId::BIGINT,LogicalTypeId::BIGINT,LogicalTypeId::BLOB};
    for (auto name : {"id_template","handle","ordinal","block_ordinal","strict_keys",
                      "retrieval_invalid_parts","retrieval_too_long_parts","retrieval_text"}) names.emplace_back(name);
    return std::move(bind);
}
unique_ptr<GlobalTableFunctionState> InitPrepare(ClientContext &context,TableFunctionInitInput &input) {
    const auto &bind=input.bind_data->Cast<PrepareBind>();
    Value threads;
    duckdb_compat::TryGetContextSetting(context,"threads",threads);
    auto state=make_uniq<PrepareState>();
    Value cache_size;
    duckdb_compat::TryGetContextSetting(context,"anofox_tab_text_cache_size",cache_size);
    const auto budget=cache_size.GetValue<int64_t>()==0 ? 0 :
        std::min<size_t>(std::min<uint64_t>(32768,cache_size.GetValue<int64_t>())*4096,BufferManager::GetBufferManager(context).GetMaxMemory()/16);
    state->preparation=std::make_shared<Preparation>(context,bind.id_type,bind.region,bind.truncate,
        (std::min)(static_cast<size_t>(TextMaxWorkers(&context)),
                   static_cast<size_t>((std::max)(int64_t(1),threads.GetValue<int64_t>()))),budget);
    auto registry=Registry(context);
    std::lock_guard<std::mutex> guard(registry->mutex);
    state->handle=registry->next++;
    registry->executions.emplace(state->handle,state->preparation);
    return std::move(state);
}
OperatorResultType Prepare(ExecutionContext &execution,TableFunctionInput &data,DataChunk &input,DataChunk &output) {
    TextInterruptScope scope(&execution.client);
    auto &state=data.global_state->Cast<PrepareState>();
    const auto swap=BufferManager::GetBufferManager(execution.client).GetUsedSwap();
    if (swap && !state.spill_announced) {
        state.spill_announced=true;
        AnofoxTrace(AnofoxLogLevel::Info,"text_dedupe: phase=spill bytes="+std::to_string(swap));
    }
    UnifiedVectorFormat lists,children;
    input.data[3].ToUnifiedFormat(input.size(),lists);
    auto &child=ListVector::GetEntry(input.data[3]);
    child.ToUnifiedFormat(ListVector::GetListSize(input.data[3]),children);
    const auto entries=UnifiedVectorFormat::GetData<list_entry_t>(lists);
    const auto strings=UnifiedVectorFormat::GetData<string_t>(children);
    vector<StoredRecord> tile;
    vector<unique_ptr<ScopedWorkspace>> tile_workspaces;
    size_t tile_bytes=0;
    const auto first=state.input_row;
    for (idx_t row=first;row<input.size() && tile.size()<64;++row) {
        TextInterruptScope::Check();
        const auto list_index=lists.sel->get_index(row);
        if (!lists.validity.RowIsValid(list_index)) throw InvalidInputException("text_dedupe_clusters: NULL internal values list");
        const auto entry=entries[list_index];
        vector<std::optional<std::string_view>> values;
        for (idx_t i=0;i<entry.length;++i) {
            auto index=children.sel->get_index(entry.offset+i);
            if (!children.validity.RowIsValid(index)) values.emplace_back();
            else values.emplace_back(std::string_view(strings[index].GetDataUnsafe(),strings[index].GetSize()));
        }
        vector<string> kinds;
        const auto kind_list=input.GetValue(4,row);
        if (kind_list.IsNull()) throw InvalidInputException("text_dedupe_clusters: NULL internal kinds list");
        for (const auto &kind : ListValue::GetChildren(kind_list)) kinds.push_back(kind.IsNull() ? "" : kind.GetValue<string>());
        if (input.GetValue(2,row).IsNull() || input.GetValue(2,row).GetValue<uint64_t>()!=state.preparation->rows.Count()+tile.size())
            throw InternalException("text_dedupe_clusters: non-monotonic prepared ordinal");
        const auto ordinal=input.GetValue(2,row).GetValue<uint64_t>();
        const auto id=input.GetValue(0,row);
        const auto block=input.GetValue(1,row).GetValue<uint64_t>();
        if (block<state.last_block) throw InternalException("text_dedupe_clusters: non-monotonic prepared block");
        size_t estimate=values.size()*128*1024;
        if (id.type().id()==LogicalTypeId::VARCHAR) estimate+=4*StringValue::Get(id).size();
        for (const auto &value : values) if (value) estimate+=16*std::min<size_t>(value->size(),65536);
        if (!tile.empty() && tile_bytes+estimate>32*1024*1024) break;
        tile_workspaces.push_back(make_uniq<ScopedWorkspace>(BufferManager::GetBufferManager(execution.client),estimate));
        tile_bytes+=estimate;
        state.last_block=block;
        tile.push_back(state.preparation->PrepareInputViews(id,block,values,kinds));
        ++state.input_row;
    }
    auto statuses=state.preparation->AppendBatch(std::move(tile));
    for (idx_t row=0;row<statuses.size();++row) {
        auto &status=statuses[row];
        vector<Value> strict;
        for (const auto &key : status.strict_keys)
            strict.push_back(Value::STRUCT({{"column_ordinal",Value::BIGINT(key.first)},{"value",Bytes(key.second)}}));
        output.SetValue(0,row,input.GetValue(0,first+row)); output.SetValue(1,row,Value::UBIGINT(state.handle));
        output.SetValue(2,row,input.GetValue(2,first+row)); output.SetValue(3,row,input.GetValue(1,first+row));
        output.SetValue(4,row,Value::LIST(StrictKeyType(),strict));
        output.SetValue(5,row,Value::BIGINT(status.invalid_parts)); output.SetValue(6,row,Value::BIGINT(status.too_long_parts));
        Value hub_key(LogicalTypeId::BLOB);
        if (status.retrieval_available) {
            unsigned char digest[SHA256_DIGEST_LENGTH];
            SHA256(reinterpret_cast<const unsigned char *>(status.text.data()),status.text.size(),digest);
            hub_key=Value::BLOB(digest,SHA256_DIGEST_LENGTH);
        }
        output.SetValue(7,row,hub_key);
    }
    duckdb_compat::SetChildCardinality(output,statuses.size());
    if (state.input_row<input.size()) return OperatorResultType::HAVE_MORE_OUTPUT;
    state.input_row=0;
    return OperatorResultType::NEED_MORE_INPUT;
}
}
std::shared_ptr<Preparation> GetPreparedExecution(ClientContext &context,uint64_t handle) {
    auto registry=Registry(context);
    std::lock_guard<std::mutex> guard(registry->mutex);
    auto found=registry->executions.find(handle);
    if (found==registry->executions.end()) throw InvalidInputException("text_dedupe_clusters: expired preparation handle");
    return found->second;
}
void RegisterDedupeInternalFunctions(ExtensionLoader &loader) {
    TableFunction prepare("__anofox_text_dedupe_prepare",{LogicalTypeId::TABLE,LogicalTypeId::VARCHAR,LogicalTypeId::BOOLEAN},
                          nullptr,BindPrepare,InitPrepare);
    prepare.in_out_function=Prepare;
    prepare.order_preservation_type=OrderPreservationType::INSERTION_ORDER;
    loader.RegisterFunction(prepare);
    TableFunction knn("__anofox_text_dedupe_knn",{LogicalTypeId::TABLE,LogicalTypeId::BIGINT},nullptr,BindKnn,InitKnn);
    knn.in_out_function=Knn;
    knn.order_preservation_type=OrderPreservationType::INSERTION_ORDER;
    duckdb_compat::AddNamedParameter(knn,"retrieval",LogicalTypeId::VARCHAR);
    loader.RegisterFunction(knn);
    TableFunction strict("__anofox_text_dedupe_strict",{LogicalTypeId::TABLE,LogicalTypeId::BIGINT,LogicalType::LIST(LogicalTypeId::VARCHAR)},nullptr,BindStrict,InitStrict);
    strict.in_out_function=Strict; strict.in_out_function_final=FinishStrict;
    strict.order_preservation_type=OrderPreservationType::INSERTION_ORDER;
    loader.RegisterFunction(strict);
}
} // namespace dedupe
} // namespace anofox
} // namespace duckdb
